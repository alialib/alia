// This is a tool that generates font sets (see `alia/platform/fonts.h`).
//
// Usage: alia_asset_builder <manifest.yaml>... --name <name> --out-dir <dir>
// [--cache-dir <dir>]
//
// It reads one or more YAML manifests, gets the fonts that they list and
// generates a single font set with all of them.
//
// Fonts that are given by URL are downloaded, and the manifest must also give
// the SHA-256 hash of each file, so that it can't change without anyone
// noticing. Downloads are kept in the cache directory, under names that are
// their hashes. (By default, that's a directory for temporary files.)
//
// The tool writes the following to the output directory:
//
// - `<name>.h` declares the font set (`<name>`), along with constants for the
//   index of each font (`<name>_<font ID>`) and the codepoint of each icon
//   (`<name>_<font ID>_icon_<icon>`).
//
// - `<name>.cpp` defines the font set. Its representations are chosen when
//   it's compiled, by defining ALIA_FONT_SET_HAS_ATLAS and
//   ALIA_FONT_SET_HAS_FILES as 0 or 1.
//
// - `<name>_atlas.cpp` defines the MSDF atlas of the fonts.
//
// - `files/<font ID>.ttf` is the font itself, for engines that use font files
//   (e.g., the browser, through `@font-face`). Each one has the same glyphs as
//   the atlas, and its variable axes are pinned to the manifest's values (or
//   to their defaults), so text looks the same either way.
//
// - `licenses/<font ID>.txt` is the license of the font, if the manifest gives
//   one (as `license`). It should go wherever the font goes.
//
// Text fonts get the glyphs for printable ASCII. Icon fonts (the ones with a
// list of `icons` in the manifest) only get the glyphs for those icons, whose
// codepoints are looked up in a `.codepoints` file, as Google publishes for
// its icon fonts.

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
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
#include <picosha2.h>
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

// font that's listed in a manifest
struct font_entry
{
    // path to the font file, once it's been resolved or downloaded
    std::string path;
    // ID from the manifest - This must be a valid C identifier.
    std::string id;
    // name and codepoint of each icon, in the order of the manifest - This is
    // empty for a text font, which gets the glyphs for printable ASCII.
    std::vector<std::pair<std::string, uint32_t>> icon_codepoints;
    // tag and value of each variable axis that the manifest sets
    std::vector<std::pair<std::string, double>> variation_axes;
    // path to the font's license, or empty if the manifest doesn't give one
    std::string license_path;
    std::string family;
    int weight = 400;
    // index (in `typeface_roles`) of the role that this font fills, or -1 if
    // it doesn't fill one
    int role = -1;
    // index (in `standard_icons`) and codepoint of each standard icon that
    // this font provides
    std::vector<std::pair<int, uint32_t>> standard_icons;
};

// name that manifests use for something that Alia enumerates
struct enum_name
{
    char const* name;
    char const* enumerator;
};

// The following tables are in the order of the corresponding enums. (The
// generated code checks that.)
static enum_name const typeface_roles[] = {
    {"sans", "ALIA_SHELL_TYPEFACE_SANS"},
    {"sans_bold", "ALIA_SHELL_TYPEFACE_SANS_BOLD"},
    {"mono", "ALIA_SHELL_TYPEFACE_MONO"},
    {"icons", "ALIA_SHELL_TYPEFACE_ICONS"},
};
static enum_name const standard_icons[] = {
    {"check", "ALIA_STANDARD_ICON_CHECK"},
};

// Get the index of `name` in `names`. Return -1 if it isn't there.
template<size_t Count>
static int
find_enum_name(enum_name const (&names)[Count], std::string const& name)
{
    for (size_t i = 0; i < Count; ++i)
    {
        if (name == names[i].name)
            return static_cast<int>(i);
    }
    return -1;
}

static int
apply_variation_axes(
    font_entry const& entry,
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

    std::unordered_map<std::string, msdfgen::FontVariationAxis const*>
        axis_lookup;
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

// Get the cap height of `face`, in font units (like `face->ascender`).
static double
cap_height_font_units(FT_Face face)
{
    TT_OS2 const* os2
        = static_cast<TT_OS2 const*>(FT_Get_Sfnt_Table(face, FT_SFNT_OS2));
    if (os2 && os2->sCapHeight != 0)
        return static_cast<double>(os2->sCapHeight);
    if (FT_Load_Char(face, 'H', FT_LOAD_NO_SCALE) == 0)
        return static_cast<double>(face->glyph->metrics.horiBearingY);
    return static_cast<double>(face->ascender);
}

// Do what `apply_variation_axes` does (with the same matching and clamping of
// axes) for a FreeType face that isn't managed by msdfgen. `ft_library` must
// be the library that owns `face`. Return 0 on success.
static int
apply_variation_axes_ft(
    font_entry const& entry, FT_Face face, FT_Library ft_library)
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

// Get the suffix that stands for `icon_name` in the generated constants
// (`<name>_<font ID>_icon_<suffix>`). Names that start with a digit get the
// prefix `cp_`.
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

// Read the `.codepoints` file at `path` into `out`, as a map from icon names
// to codepoints. Each line of the file has the name of an icon followed by its
// codepoint in hexadecimal (without a prefix). Return 0 on success.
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
        // Trim whitespace from both ends of the line.
        size_t a = 0;
        while (a < line.size()
               && (line[a] == ' ' || line[a] == '\t' || line[a] == '\r'))
            ++a;
        while (!line.empty()
               && (line.back() == ' ' || line.back() == '\t'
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
usage(char const* prog)
{
    fprintf(
        stderr,
        "Usage: %s <manifest.yaml>... --name <name> --out-dir <dir>"
        " [--cache-dir <dir>]\n",
        prog);
}

static int
get_download(
    std::string const& url,
    std::string const& sha256,
    fs::path const& cache_dir,
    fs::path& out_path);

// Get the file that's described by the field `field` of the manifest entry
// `entry`, downloading it if necessary, and store its path in `out_path`. The
// field gives the file either as a `path` (which can be relative to
// `manifest_dir`) or as a `url` with the `sha256` hash of its contents. Return
// 0 on success.
static int
get_manifest_file(
    YAML::Node const& entry,
    std::string const& font_id,
    char const* field,
    fs::path const& manifest_dir,
    fs::path const& cache_dir,
    std::string& out_path)
{
    YAML::Node const file = entry[field];
    if (!file || !file.IsMap()
        || file["path"].IsDefined() == file["url"].IsDefined())
    {
        fprintf(
            stderr,
            "Font '%s': '%s' must have either a 'path' or a 'url'\n",
            font_id.c_str(),
            field);
        return 1;
    }

    try
    {
        if (file["path"])
        {
            fs::path path(file["path"].as<std::string>());
            if (!path.is_absolute())
                path = manifest_dir / path;
            out_path = path.lexically_normal().string();
            if (!fs::is_regular_file(out_path))
            {
                fprintf(
                    stderr,
                    "Font '%s': file not found: %s\n",
                    font_id.c_str(),
                    out_path.c_str());
                return 1;
            }
            return 0;
        }

        std::string const url = file["url"].as<std::string>();
        std::string const sha256
            = file["sha256"] ? file["sha256"].as<std::string>() : "";
        fs::path path;
        if (get_download(url, sha256, cache_dir, path) != 0)
        {
            fprintf(
                stderr,
                "Font '%s': couldn't get the file for '%s'\n",
                font_id.c_str(),
                field);
            return 1;
        }
        out_path = path.lexically_normal().string();
    }
    catch (YAML::Exception const& e)
    {
        fprintf(
            stderr, "Font '%s': '%s': %s\n", font_id.c_str(), field, e.what());
        return 1;
    }
    return 0;
}

// Read the parts of `entry` that describe the font (rather than saying where
// it comes from) into `fe`. Return 0 on success.
static int
load_font_info(YAML::Node const& entry, font_entry& fe)
{
    try
    {
        if (!entry["family"])
        {
            fprintf(stderr, "Font '%s': missing 'family'\n", fe.id.c_str());
            return 1;
        }
        fe.family = entry["family"].as<std::string>();
        for (unsigned char c : fe.family)
        {
            // This is written into C and CSS strings.
            if (c == '"' || c == '\\' || c < 0x20)
            {
                fprintf(
                    stderr,
                    "Font '%s': unsupported character in 'family'\n",
                    fe.id.c_str());
                return 1;
            }
        }

        if (entry["weight"])
            fe.weight = entry["weight"].as<int>();
        if (fe.weight < 1 || fe.weight > 1000)
        {
            fprintf(
                stderr,
                "Font '%s': 'weight' must be from 1 to 1000\n",
                fe.id.c_str());
            return 1;
        }

        if (entry["role"])
        {
            std::string role = entry["role"].as<std::string>();
            fe.role = find_enum_name(typeface_roles, role);
            if (fe.role < 0)
            {
                fprintf(
                    stderr,
                    "Font '%s': unknown role '%s'\n",
                    fe.id.c_str(),
                    role.c_str());
                return 1;
            }
        }
    }
    catch (YAML::Exception const& e)
    {
        fprintf(stderr, "Font '%s': %s\n", fe.id.c_str(), e.what());
        return 1;
    }
    return 0;
}

// Read the `standard_icons` of `entry` into `fe`, whose icons must already be
// loaded. Return 0 on success.
static int
load_standard_icons(YAML::Node const& entry, font_entry& fe)
{
    YAML::Node node = entry["standard_icons"];
    if (!node)
        return 0;
    if (!node.IsMap())
    {
        fprintf(
            stderr,
            "Font '%s': 'standard_icons' must be a mapping of standard icons "
            "to icon names\n",
            fe.id.c_str());
        return 1;
    }
    for (auto const& item : node)
    {
        std::string which = item.first.as<std::string>();
        std::string icon = item.second.as<std::string>();
        int index = find_enum_name(standard_icons, which);
        if (index < 0)
        {
            fprintf(
                stderr,
                "Font '%s': unknown standard icon '%s'\n",
                fe.id.c_str(),
                which.c_str());
            return 1;
        }
        bool found = false;
        for (auto const& ic : fe.icon_codepoints)
        {
            if (ic.first == icon)
            {
                fe.standard_icons.push_back({index, ic.second});
                found = true;
            }
        }
        if (!found)
        {
            fprintf(
                stderr,
                "Font '%s': standard icon '%s' uses '%s', which isn't one of "
                "the font's 'icons'\n",
                fe.id.c_str(),
                which.c_str(),
                icon.c_str());
            return 1;
        }
    }
    return 0;
}

// Append the fonts that are listed in the manifest at `manifest_path` to
// `font_entries`. `seen_ids` has the IDs from the manifests that were loaded
// before this one. Return 0 on success.
static int
load_manifest_fonts(
    char const* manifest_path,
    fs::path const& cache_dir,
    std::vector<font_entry>& font_entries,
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

        YAML::Node icons_node = entry["icons"];
        YAML::Node axes_node = entry["axes"];
        bool has_icons_list = icons_node && icons_node.IsSequence();
        bool has_icons = has_icons_list && icons_node.size() > 0;
        if (has_icons != entry["codepoints"].IsDefined())
        {
            fprintf(
                stderr,
                "Font '%s': 'icons' and 'codepoints' must be given together\n",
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

        font_entry fe;
        fe.id = id;
        if (load_font_info(entry, fe) != 0)
            return 1;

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
                if (!axis_item.first.IsScalar()
                    || !axis_item.second.IsScalar())
                {
                    fprintf(
                        stderr,
                        "Font '%s': axis entries must be scalar tag/value "
                        "pairs\n",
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

        if (get_manifest_file(
                entry, id, "font", manifest_dir, cache_dir, fe.path)
            != 0)
        {
            return 1;
        }

        if (entry["license"]
            && get_manifest_file(
                   entry,
                   id,
                   "license",
                   manifest_dir,
                   cache_dir,
                   fe.license_path)
                   != 0)
        {
            return 1;
        }

        if (has_icons)
        {
            std::string cp_path;
            if (get_manifest_file(
                    entry, id, "codepoints", manifest_dir, cache_dir, cp_path)
                != 0)
            {
                return 1;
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
                            "identifier suffix after sanitization (e.g. "
                            "'%s')\n",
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

        if (load_standard_icons(entry, fe) != 0)
            return 1;

        font_entries.push_back(std::move(fe));
    }

    return 0;
}

// Write the font file for `entry` to `out_path`: the font with only the glyphs
// for `codepoints` and with all of its variable axes pinned (to the values in
// the manifest, or else to their defaults). Return 0 on success.
static int
write_font_file(
    font_entry const& entry,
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
    // (Browsers can't apply most axes to canvas text, so a variable font could
    // be measured differently than it's drawn.)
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
            "Font '%s': failed to pin variable axes for the font file\n",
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
            "Font '%s': failed to subset the font\n",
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
        stderr, "Wrote font file %s (%u bytes)\n", out_path.c_str(), length);
    return 0;
}

// Append data from libcurl to the file that `userdata` points to. This is a
// libcurl write callback.
static size_t
curl_write_file(void* ptr, size_t size, size_t nmemb, void* userdata)
{
    FILE* fp = static_cast<FILE*>(userdata);
    size_t n = size * nmemb;
    return fp ? fwrite(ptr, 1, n, fp) : 0;
}

// Download `url` to `dest_path`. Return 0 on success.
static int
download_url(char const* url, std::string const& dest_path)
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
// already exists, this can either fail or replace it. Return true on success.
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

// Compute the SHA-256 hash of the file at `path`, in lowercase hexadecimal.
// Return an empty string if the file can't be read.
static std::string
hash_file(fs::path const& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return "";
    std::vector<unsigned char> hash(picosha2::k_digest_size);
    picosha2::hash256(in, hash.begin(), hash.end());
    return picosha2::bytes_to_hex_string(hash.begin(), hash.end());
}

// Get the file at `url`, whose hash must be `sha256`, and store its path in
// `out_path`. If it isn't in the cache already, download it and add it. If
// `sha256` is empty, fail and report what the hash currently is, which helps
// when adding a font to a manifest.
//
// Build steps that run in parallel can share a cache directory, so the file
// is downloaded under a name that's unique to this process and only gets its
// real name once it's complete and its hash has been checked.
//
// Return 0 on success.
static int
get_download(
    std::string const& url,
    std::string const& sha256,
    fs::path const& cache_dir,
    fs::path& out_path)
{
    bool const is_hash
        = sha256.size() == 64
       && sha256.find_first_not_of("0123456789abcdef") == std::string::npos;
    if (!sha256.empty() && !is_hash)
    {
        fprintf(
            stderr,
            "'%s' isn't a SHA-256 hash (in lowercase hexadecimal)\n",
            sha256.c_str());
        return 1;
    }

    if (is_hash)
    {
        out_path = cache_dir / sha256;
        if (fs::is_regular_file(out_path))
            return 0;
    }
    fs::create_directories(cache_dir);

#ifdef _WIN32
    unsigned long pid = GetCurrentProcessId();
#else
    unsigned long pid = static_cast<unsigned long>(getpid());
#endif
    fs::path const tmp_path
        = cache_dir / ("download." + std::to_string(pid) + ".tmp");

    fprintf(stderr, "Downloading %s\n", url.c_str());
    int result = download_url(url.c_str(), tmp_path.string());
    if (result == 0)
    {
        std::string const actual = hash_file(tmp_path);
        if (!is_hash)
        {
            fprintf(
                stderr,
                "The manifest must give the SHA-256 hash of %s\n"
                "(as 'sha256'). It's currently %s.\n",
                url.c_str(),
                actual.c_str());
            result = 1;
        }
        else if (actual != sha256)
        {
            fprintf(
                stderr,
                "The contents of %s aren't what the manifest expects.\n"
                "  expected SHA-256: %s\n"
                "  actual SHA-256:   %s\n",
                url.c_str(),
                sha256.c_str(),
                actual.c_str());
            result = 1;
        }
    }
    if (result == 0 && publish_file(tmp_path, out_path))
        return 0;

    std::error_code ec;
    fs::remove(tmp_path, ec);
    if (result != 0)
        return result;

    // The rename fails if another process has already provided the file, and
    // that file is just as good.
    if (fs::is_regular_file(out_path))
        return 0;
    fprintf(stderr, "Cannot create: %s\n", out_path.string().c_str());
    return 1;
}

// Compress one channel of the MSDF atlas.
//
// The image has large regions of 0x00 and 0xff, with smooth transitions
// between them, so only those two values are run-length encoded. Each of them
// is followed by a byte that says how many times it's repeated. All other
// values are stored as they are. (`alia_font_atlas_decompress` reverses this.)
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

// Write `data` to `f` as the contents of a byte array in C.
static void
write_bytes(std::ostream& f, std::vector<uint8_t> const& data)
{
    static char const digits[] = "0123456789abcdef";
    for (size_t i = 0; i < data.size(); ++i)
    {
        f << (i % 12 == 0 ? "\n    " : " ") << "0x" << digits[data[i] >> 4]
          << digits[data[i] & 0xf] << ",";
    }
}

int
main(int argc, char const* const* argv)
{
    std::vector<char const*> positionals;
    fs::path cache_dir = fs::temp_directory_path() / "alia_font_cache";
    char const* name_arg = nullptr;
    char const* out_dir_arg = nullptr;

    for (int i = 1; i < argc; ++i)
    {
        if (strcmp(argv[i], "--cache-dir") == 0 && i + 1 < argc)
        {
            cache_dir = argv[++i];
            continue;
        }
        if (strcmp(argv[i], "--name") == 0 && i + 1 < argc)
        {
            name_arg = argv[++i];
            continue;
        }
        if (strcmp(argv[i], "--out-dir") == 0 && i + 1 < argc)
        {
            out_dir_arg = argv[++i];
            continue;
        }
        positionals.push_back(argv[i]);
    }
    if (positionals.empty() || !name_arg || !out_dir_arg)
    {
        usage(argv[0]);
        return 1;
    }

    std::string const set_name = name_arg;
    if (!is_valid_c_identifier(set_name))
    {
        fprintf(stderr, "--name must be a valid C identifier\n");
        return 1;
    }
    fs::path const out_dir = out_dir_arg;
    fs::path const font_file_dir = out_dir / "files";
    fs::create_directories(font_file_dir);
    fs::path const license_dir = out_dir / "licenses";
    fs::create_directories(license_dir);

    // The positional arguments are the manifests.

    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK)
    {
        fprintf(stderr, "curl_global_init failed\n");
        return 1;
    }

    std::vector<font_entry> font_entries;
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

    for (font_entry const& entry : font_entries)
    {
        if (entry.license_path.empty())
            continue;
        std::error_code ec;
        fs::copy_file(
            entry.license_path,
            license_dir / (entry.id + ".txt"),
            fs::copy_options::overwrite_existing,
            ec);
        if (ec)
        {
            fprintf(
                stderr,
                "Font '%s': cannot copy the license: %s\n",
                entry.id.c_str(),
                ec.message().c_str());
            return 1;
        }
    }

    // Work out which font fills each role.
    constexpr size_t role_count = std::size(typeface_roles);
    constexpr size_t standard_icon_count = std::size(standard_icons);
    std::vector<int> role_fonts(role_count, -1);
    std::vector<uint32_t> standard_icon_codepoints(standard_icon_count, 0);
    for (size_t f = 0; f < font_entries.size(); ++f)
    {
        font_entry const& entry = font_entries[f];
        if (entry.role < 0)
            continue;
        char const* role = typeface_roles[entry.role].name;
        if (role_fonts[entry.role] >= 0)
        {
            fprintf(
                stderr,
                "Fonts '%s' and '%s' both have the role '%s'\n",
                font_entries[role_fonts[entry.role]].id.c_str(),
                entry.id.c_str(),
                role);
            return 1;
        }
        role_fonts[entry.role] = static_cast<int>(f);
    }
    int const icon_role = find_enum_name(typeface_roles, "icons");
    for (font_entry const& entry : font_entries)
    {
        if (!entry.standard_icons.empty() && entry.role != icon_role)
        {
            fprintf(
                stderr,
                "Font '%s': only the font with the role 'icons' can have "
                "'standard_icons'\n",
                entry.id.c_str());
            return 1;
        }
        for (auto const& icon : entry.standard_icons)
            standard_icon_codepoints[icon.first] = icon.second;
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

        {
            // Give the font file the same glyphs as the atlas.
            std::vector<uint32_t> codepoints;
            for (GlyphGeometry const& g : font_geometry.getGlyphs())
                codepoints.push_back(static_cast<uint32_t>(g.getCodepoint()));
            std::string const out_path
                = (font_file_dir / (font_entries[f].id + ".ttf")).string();
            if (write_font_file(font_entries[f], codepoints, out_path) != 0)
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

    // Pack the glyphs into the atlas.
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

    // Assign the edges of each glyph to the channels of the distance field.
    unsigned long long seed = 0;
    for (GlyphGeometry& g : glyphs)
    {
        seed *= 6364136223846793005ull;
        seed += 1442695040888963407ull;
        g.edgeColoring(msdfgen::edgeColoringInkTrap, 3.0, seed);
    }

    // Generate the image of the atlas, with floating point channels.
    using atlas_storage = BitmapAtlasStorage<float, 3>;
    ImmediateAtlasGenerator<float, 3, msdfGenerator, atlas_storage> generator(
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

    // Convert the image to 8 bits per channel, split it into its channels and
    // compress each one.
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

    float const dist_range
        = static_cast<float>(px_range.upper - px_range.lower);
    float const em_sz = static_cast<float>(em_size);
    char const* const notice
        = "// This was generated by `alia_asset_builder`.\n\n";

    // Write the header.
    fs::path const header_path = out_dir / (set_name + ".h");
    {
        std::string const guard = set_name + "_GENERATED_H";
        std::ofstream f(header_path);
        f << notice << "#ifndef " << guard << "\n#define " << guard
          << "\n\n#include <alia/platform/fonts.h>\n\n"
          << "ALIA_EXTERN_C_BEGIN\n\nextern alia_font_set const " << set_name
          << ";\n\n// index of each font in the set\nenum\n{\n";
        for (size_t i = 0; i < font_entries.size(); ++i)
        {
            f << "    " << set_name << "_" << font_entries[i].id << " = " << i
              << ",\n";
        }
        f << "};\n";
        for (font_entry const& entry : font_entries)
        {
            if (entry.icon_codepoints.empty())
                continue;
            f << "\n// codepoints of the icons in `" << entry.id
              << "`\nenum\n{\n";
            for (auto const& ic : entry.icon_codepoints)
            {
                f << "    " << set_name << "_" << entry.id << "_icon_"
                  << icon_name_c_suffix(ic.first) << " = " << ic.second
                  << ",\n";
            }
            f << "};\n";
        }
        f << "\nALIA_EXTERN_C_END\n\n#endif\n";
        if (!f.flush())
        {
            fprintf(stderr, "Cannot write %s\n", header_path.string().c_str());
            return 1;
        }
    }

    // Write the font set.
    fs::path const set_path = out_dir / (set_name + ".cpp");
    {
        std::ofstream f(set_path);
        f << notice << "#include \"" << set_name << ".h\"\n\n";

        f << "// The arrays below are in the order of these enums.\n";
        for (size_t i = 0; i < role_count; ++i)
        {
            f << "static_assert(" << typeface_roles[i].enumerator
              << " == " << i << ");\n";
        }
        f << "static_assert(ALIA_SHELL_TYPEFACE_ROLE_COUNT == " << role_count
          << ");\n";
        for (size_t i = 0; i < standard_icon_count; ++i)
        {
            f << "static_assert(" << standard_icons[i].enumerator
              << " == " << i << ");\n";
        }
        f << "static_assert(ALIA_STANDARD_ICON_COUNT == "
          << standard_icon_count << ");\n\n";

        f << "#if ALIA_FONT_SET_HAS_ATLAS\nextern \"C\" alia_font_atlas const "
          << set_name << "_atlas;\n#endif\n\n";

        f << "static alia_font_info const fonts[] = {\n";
        for (font_entry const& entry : font_entries)
        {
            f << "    {\"" << entry.id << "\", \"" << entry.family << "\", "
              << entry.weight << ", "
              << (entry.icon_codepoints.empty() ? "false" : "true") << "},\n";
        }
        f << "};\n\nalia_font_set const " << set_name
          << " = {\n    fonts,\n    " << font_entries.size() << ",\n    {";
        for (size_t i = 0; i < role_count; ++i)
        {
            f << (i ? ", " : "");
            if (role_fonts[i] < 0)
                f << "ALIA_FONT_NONE";
            else
                f << role_fonts[i];
        }
        f << "},\n    {";
        for (size_t i = 0; i < standard_icon_count; ++i)
            f << (i ? ", " : "") << standard_icon_codepoints[i];
        f << "},\n#if ALIA_FONT_SET_HAS_ATLAS\n    &" << set_name
          << "_atlas,\n#else\n    nullptr,\n#endif\n"
          << "#if ALIA_FONT_SET_HAS_FILES\n    \"fonts/\",\n#else\n"
          << "    nullptr,\n#endif\n};\n";
        if (!f.flush())
        {
            fprintf(stderr, "Cannot write %s\n", set_path.string().c_str());
            return 1;
        }
    }

    // Write the atlas.
    fs::path const atlas_path = out_dir / (set_name + "_atlas.cpp");
    {
        std::ofstream f(atlas_path);
        f << notice << "#include <alia/platform/fonts.h>\n\nnamespace {\n\n";

        std::vector<size_t> kerning_pair_counts;
        for (size_t font_idx = 0; font_idx < fonts.size(); ++font_idx)
        {
            std::string const& symid = font_entries[font_idx].id;
            FontGeometry const& fg = fonts[font_idx];
            auto range = fg.getGlyphs();

            f << "alia_msdf_glyph const " << symid << "_glyphs[] = {\n";
            f << std::showpoint;
            for (GlyphGeometry const* it = range.begin(); it != range.end();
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
            f << "};\n\n";

            // Write the kerning pairs, which msdf-atlas-gen identifies by
            // glyph index, in terms of codepoints.
            std::vector<std::string> kp_lines;
            for (auto const& kv : fg.getKerning())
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
                        + "f },\n");
                }
            }
            kerning_pair_counts.push_back(kp_lines.size());
            if (!kp_lines.empty())
            {
                f << "alia_msdf_kerning_pair const " << symid
                  << "_kerning_pairs[] = {\n";
                for (std::string const& line : kp_lines)
                    f << line;
                f << "};\n\n";
            }
        }

        f << "alia_msdf_font_description const fonts[] = {\n";
        for (size_t font_idx = 0; font_idx < fonts.size(); ++font_idx)
        {
            std::string const& symid = font_entries[font_idx].id;
            FontGeometry const& fg = fonts[font_idx];
            msdfgen::FontMetrics const& m = fg.getMetrics();
            size_t const kerning_pair_count = kerning_pair_counts[font_idx];
            f << "    { {" << std::showpoint << static_cast<float>(m.emSize)
              << "f, " << static_cast<float>(m.lineHeight) << "f, "
              << static_cast<float>(m.ascenderY) << "f, "
              << static_cast<float>(m.descenderY) << "f, "
              << static_cast<float>(m.underlineY) << "f, "
              << static_cast<float>(m.underlineThickness) << "f, "
              << static_cast<float>(cap_heights[font_idx]) << "f}, {"
              << dist_range << "f, 0.f, " << em_sz << "f, "
              << static_cast<float>(w) << "f, " << static_cast<float>(h)
              << "f}, " << symid << "_glyphs, "
              << (fg.getGlyphs().end() - fg.getGlyphs().begin()) << ", "
              << (kerning_pair_count ? symid + "_kerning_pairs" : "nullptr")
              << ", " << kerning_pair_count << " },\n";
        }
        f << "};\n\n";

        f << "uint8_t const red[] = {";
        write_bytes(f, rle_r);
        f << "\n};\n\nuint8_t const green[] = {";
        write_bytes(f, rle_g);
        f << "\n};\n\nuint8_t const blue[] = {";
        write_bytes(f, rle_b);
        f << "\n};\n\n} // namespace\n\n";

        f << "extern \"C\" alia_font_atlas const " << set_name
          << "_atlas;\nalia_font_atlas const " << set_name
          << "_atlas = {\n    fonts,\n    " << w << ",\n    " << h
          << ",\n    {red, green, blue},\n"
             "    {sizeof(red), sizeof(green), sizeof(blue)},\n};\n";
        if (!f.flush())
        {
            fprintf(stderr, "Cannot write %s\n", atlas_path.string().c_str());
            return 1;
        }
    }

    fprintf(
        stderr,
        "Wrote font set %s to %s (atlas %dx%d, RLE R=%zu G=%zu B=%zu "
        "total=%zu bytes)\n",
        set_name.c_str(),
        out_dir.string().c_str(),
        w,
        h,
        rle_r.size(),
        rle_g.size(),
        rle_b.size(),
        rle_r.size() + rle_g.size() + rle_b.size());
    curl_global_cleanup();
    return 0;
}
