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

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// msdfgen only declares the functions that use FreeType's types if FreeType
// has already been included.
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H
#include FT_TRUETYPE_TABLES_H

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

namespace fs = std::filesystem;

namespace {

// UTILITIES

// Stop with an error. The arguments are combined to form the message. Errors
// are exceptions, which `main` reports. Callers that know more about what went
// wrong (e.g., which font it was for) catch them and add to the message.
template<class... Args>
[[noreturn]] void
fail(Args const&... args)
{
    std::ostringstream message;
    (message << ... << args);
    throw std::runtime_error(message.str());
}

// deleter that destroys an object by calling `Destroy`
template<auto Destroy>
struct destroy_with
{
    template<class T>
    void
    operator()(T* object) const
    {
        Destroy(object);
    }
};

// owning pointer to an object from a C library, which is destroyed by calling
// `Destroy`
template<class T, auto Destroy>
using handle = std::unique_ptr<T, destroy_with<Destroy>>;

bool
is_valid_c_identifier(std::string const& s)
{
    return !s.empty() && !(s[0] >= '0' && s[0] <= '9')
        && s.find_first_not_of(
               "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
               "abcdefghijklmnopqrstuvwxyz"
               "0123456789_")
               == std::string::npos;
}

void
write_file(fs::path const& path, std::string const& contents)
{
    // This is always binary, so that the output is the same on every platform.
    std::ofstream file(path, std::ios::binary);
    file << contents;
    file.close();
    if (!file)
        fail("cannot write ", path.string());
}

// FONT SETS

// name that manifests use for something that Alia enumerates
struct enum_name
{
    char const* name;
    char const* enumerator;
};

// The following tables are in the order of the corresponding enums. (The
// generated code checks that.)
constexpr enum_name typeface_roles[] = {
    {"sans", "ALIA_SHELL_TYPEFACE_SANS"},
    {"sans_bold", "ALIA_SHELL_TYPEFACE_SANS_BOLD"},
    {"mono", "ALIA_SHELL_TYPEFACE_MONO"},
    {"icons", "ALIA_SHELL_TYPEFACE_ICONS"},
};
constexpr enum_name standard_icons[] = {
    {"check", "ALIA_STANDARD_ICON_CHECK"},
};

constexpr size_t typeface_role_count = std::size(typeface_roles);
constexpr size_t standard_icon_count = std::size(standard_icons);

// Get the index of `name` in `names`. `description` is what the names are for.
template<size_t Count>
size_t
find_enum_name(
    enum_name const (&names)[Count],
    std::string const& name,
    char const* description)
{
    for (size_t i = 0; i != Count; ++i)
    {
        if (name == names[i].name)
            return i;
    }
    fail("unknown ", description, " '", name, "'");
}

struct icon_entry
{
    // name of the icon in the font
    std::string name;
    // what stands for the icon in the names of generated constants
    std::string identifier;
    uint32_t codepoint;
};

struct axis_setting
{
    // tag of the axis
    std::string tag;
    double value;
};

struct font_entry
{
    // ID from the manifest - This is a valid C identifier.
    std::string id;
    std::string family;
    int weight = 400;
    fs::path path;
    // path to the font's license, or empty if the manifest doesn't give one
    fs::path license_path;
    // values for the font's variable axes (if it has any)
    std::vector<axis_setting> axes;
    // icons that the font provides - This is empty for a text font.
    std::vector<icon_entry> icons;
};

struct font_set
{
    // index of the font that fills each role, or -1 for a role that isn't
    // filled
    std::array<int, typeface_role_count> role_fonts;
    // codepoint of each standard icon, or 0 for an icon that has no glyph
    std::array<uint32_t, standard_icon_count> standard_icon_codepoints;
    std::vector<font_entry> fonts;

    font_set()
    {
        role_fonts.fill(-1);
        standard_icon_codepoints.fill(0);
    }
};

// DOWNLOADS

// Append data from libcurl to the `std::ofstream` that `user_data` points to.
// This is a libcurl write callback.
size_t
write_download(char* data, size_t size, size_t count, void* user_data)
{
    auto& file = *static_cast<std::ofstream*>(user_data);
    file.write(data, std::streamsize(size * count));
    return file ? size * count : 0;
}

void
download(std::string const& url, fs::path const& path)
{
    fprintf(stderr, "Downloading %s\n", url.c_str());

    std::ofstream file(path, std::ios::binary);
    if (!file)
        fail("cannot write ", path.string());

    handle<CURL, curl_easy_cleanup> curl(curl_easy_init());
    if (!curl)
        fail("cannot initialize libcurl");
    curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, write_download);
    curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &file);
    curl_easy_setopt(curl.get(), CURLOPT_FOLLOWLOCATION, 1L);
    CURLcode const result = curl_easy_perform(curl.get());
    if (result != CURLE_OK)
        fail("cannot download ", url, ": ", curl_easy_strerror(result));
    long status = 0;
    curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &status);
    if (status < 200 || status >= 300)
        fail("cannot download ", url, ": HTTP status ", status);

    // Closing the file flushes it, so this can fail (e.g., on a full disk).
    file.close();
    if (!file)
        fail("cannot write ", path.string());
}

// Rename `from` to `to` (in the same directory) as a single step. If `to`
// already exists, this can either fail or replace it. Return true on success.
bool
publish_file(fs::path const& from, fs::path const& to)
{
#ifdef _WIN32
    // `fs::rename` would replace an existing file. On Windows, that can
    // interfere with other processes that are opening the file, so use a
    // rename that fails instead.
    return MoveFileExW(from.c_str(), to.c_str(), 0) != 0;
#else
    std::error_code error;
    fs::rename(from, to, error);
    return !error;
#endif
}

unsigned long
get_process_id()
{
#ifdef _WIN32
    return GetCurrentProcessId();
#else
    return static_cast<unsigned long>(getpid());
#endif
}

// Compute the SHA-256 hash of the file at `path`, in lowercase hexadecimal.
std::string
hash_file(fs::path const& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        fail("cannot read ", path.string());
    std::vector<unsigned char> hash(picosha2::k_digest_size);
    picosha2::hash256(file, hash.begin(), hash.end());
    return picosha2::bytes_to_hex_string(hash.begin(), hash.end());
}

// Get the path to a copy of the file at `url`, whose hash must be `sha256`. If
// it isn't in the cache already, download it and add it. If `sha256` is empty,
// fail and report what the hash currently is, which helps when adding a font
// to a manifest.
//
// Build steps that run in parallel can share a cache directory, so the file is
// downloaded under a name that's unique to this process and only gets its real
// name once it's complete and its hash has been checked.
fs::path
get_download(
    std::string const& url,
    std::string const& sha256,
    fs::path const& cache_dir)
{
    if (!sha256.empty()
        && (sha256.size() != 64
            || sha256.find_first_not_of("0123456789abcdef")
                   != std::string::npos))
    {
        fail("'", sha256, "' isn't a SHA-256 hash (in lowercase hexadecimal)");
    }

    fs::path const cached_path = cache_dir / sha256;
    if (!sha256.empty() && fs::is_regular_file(cached_path))
        return cached_path;

    fs::create_directories(cache_dir);

    // temporary file that's removed unless it's been renamed
    struct temporary_file
    {
        fs::path path;
        ~temporary_file()
        {
            std::error_code error;
            fs::remove(path, error);
        }
    };
    temporary_file const temporary{
        cache_dir / ("download." + std::to_string(get_process_id()) + ".tmp")};

    download(url, temporary.path);
    std::string const actual = hash_file(temporary.path);
    if (sha256.empty())
    {
        fail(
            "the manifest must give the SHA-256 hash of ",
            url,
            "\n(as 'sha256'). It's currently ",
            actual,
            ".");
    }
    if (actual != sha256)
    {
        fail(
            "the contents of ",
            url,
            " aren't what the manifest expects.\n  expected SHA-256: ",
            sha256,
            "\n  actual SHA-256:   ",
            actual);
    }

    // The rename fails if another process has already provided the file, and
    // that file is just as good.
    if (!publish_file(temporary.path, cached_path)
        && !fs::is_regular_file(cached_path))
    {
        fail("cannot create ", cached_path.string());
    }
    return cached_path;
}

// MANIFESTS

// directories that are used to find the files that a manifest refers to
struct manifest_dirs
{
    // directory that the manifest is in
    fs::path manifest;
    fs::path cache;
};

// Get the path to the file that's described by the field `field` of the
// manifest entry `entry`, downloading it if necessary. The field gives the
// file either as a `path` (which can be relative to the manifest) or as a
// `url` with the `sha256` hash of its contents.
fs::path
get_manifest_file(
    YAML::Node const& entry, char const* field, manifest_dirs const& dirs)
{
    try
    {
        YAML::Node const file = entry[field];
        if (!file || !file.IsMap()
            || file["path"].IsDefined() == file["url"].IsDefined())
        {
            fail("must have either a 'path' or a 'url'");
        }

        if (file["url"])
        {
            return get_download(
                file["url"].as<std::string>(),
                file["sha256"].as<std::string>(std::string()),
                dirs.cache);
        }

        // (If the path is absolute, this ignores the directory.)
        fs::path const path = (dirs.manifest / file["path"].as<std::string>())
                                  .lexically_normal();
        if (!fs::is_regular_file(path))
            fail("file not found: ", path.string());
        return path;
    }
    catch (std::exception const& e)
    {
        fail("'", field, "': ", e.what());
    }
}

// Read a `.codepoints` file, which has the name of an icon on each line,
// followed by its codepoint in hexadecimal. Return a map from names to
// codepoints.
std::unordered_map<std::string, uint32_t>
load_codepoints(fs::path const& path)
{
    std::ifstream file(path);
    if (!file)
        fail("cannot read ", path.string());

    std::unordered_map<std::string, uint32_t> codepoints;
    std::string line;
    for (size_t line_number = 1; std::getline(file, line); ++line_number)
    {
        std::istringstream fields(line);
        std::string name;
        std::string codepoint;
        if (!(fields >> name) || name[0] == '#')
            continue;
        fields >> codepoint;
        char* end = nullptr;
        unsigned long const value = std::strtoul(codepoint.c_str(), &end, 16);
        if (codepoint.empty() || *end != '\0')
        {
            fail(
                path.string(),
                ":",
                line_number,
                ": expected a name and a hexadecimal codepoint");
        }
        codepoints[name] = static_cast<uint32_t>(value);
    }
    return codepoints;
}

// Load the icons that the manifest entry `entry` lists. If it doesn't list
// any, the result is empty.
std::vector<icon_entry>
load_icons(YAML::Node const& entry, manifest_dirs const& dirs)
{
    YAML::Node const names = entry["icons"];
    if (names.IsDefined() != entry["codepoints"].IsDefined())
        fail("'icons' and 'codepoints' must be given together");
    if (!names)
        return {};
    if (!names.IsSequence() || names.size() == 0)
        fail("'icons' must be a list of icon names");

    std::unordered_map<std::string, uint32_t> const codepoints
        = load_codepoints(get_manifest_file(entry, "codepoints", dirs));

    std::vector<icon_entry> icons;
    std::unordered_set<std::string> identifiers;
    std::string missing;
    for (YAML::Node const& node : names)
    {
        if (!node.IsScalar())
            fail("'icons' must be a list of icon names");
        std::string const name = node.as<std::string>();

        // Google has icons whose names start with digits.
        std::string const identifier
            = !name.empty() && name[0] >= '0' && name[0] <= '9'
                ? "cp_" + name
                : name;
        if (!is_valid_c_identifier(identifier))
            fail("the icon name '", name, "' can't be used in C identifiers");
        if (!identifiers.insert(identifier).second)
        {
            fail(
                "more than one icon would be called '",
                identifier,
                "' in the generated code");
        }

        auto const codepoint = codepoints.find(name);
        if (codepoint == codepoints.end())
            missing += " " + name;
        else
            icons.push_back({name, identifier, codepoint->second});
    }
    if (!missing.empty())
        fail("these icons aren't in the codepoints file:", missing);
    return icons;
}

// Load the font that the manifest entry `entry` describes and add it to
// `set`. `id` is its ID.
void
load_font(
    font_set& set,
    YAML::Node const& entry,
    std::string const& id,
    manifest_dirs const& dirs)
{
    font_entry font;

    if (!is_valid_c_identifier(id))
        fail("the ID must be a valid C identifier");
    for (font_entry const& other : set.fonts)
    {
        if (other.id == id)
            fail("there's more than one font with this ID");
    }
    font.id = id;

    if (!entry["family"])
        fail("missing 'family'");
    font.family = entry["family"].as<std::string>();
    for (unsigned char c : font.family)
    {
        // This is written into C and CSS strings.
        if (c == '"' || c == '\\' || c < 0x20)
            fail("unsupported character in 'family'");
    }

    if (entry["weight"])
        font.weight = entry["weight"].as<int>();
    if (font.weight < 1 || font.weight > 1000)
        fail("'weight' must be from 1 to 1000");

    if (YAML::Node const axes = entry["axes"])
    {
        if (!axes.IsMap())
            fail("'axes' must be a mapping from tags to values");
        for (auto const& axis : axes)
        {
            font.axes.push_back(
                {axis.first.as<std::string>(), axis.second.as<double>()});
        }
    }

    if (entry["role"])
    {
        std::string const role = entry["role"].as<std::string>();
        int& role_font
            = set.role_fonts[find_enum_name(typeface_roles, role, "role")];
        if (role_font >= 0)
        {
            fail(
                "'",
                set.fonts[role_font].id,
                "' already has the role '",
                role,
                "'");
        }
        role_font = static_cast<int>(set.fonts.size());
    }

    font.icons = load_icons(entry, dirs);

    if (YAML::Node const icons = entry["standard_icons"])
    {
        if (!entry["role"] || entry["role"].as<std::string>() != "icons")
        {
            fail(
                "only the font with the role 'icons' can have "
                "'standard_icons'");
        }
        if (!icons.IsMap())
        {
            fail(
                "'standard_icons' must be a mapping from standard icons to "
                "icon names");
        }
        for (auto const& item : icons)
        {
            size_t const standard_icon = find_enum_name(
                standard_icons, item.first.as<std::string>(), "standard icon");
            std::string const name = item.second.as<std::string>();
            auto const icon = std::find_if(
                font.icons.begin(),
                font.icons.end(),
                [&](icon_entry const& icon) { return icon.name == name; });
            if (icon == font.icons.end())
            {
                fail(
                    "'standard_icons' uses '",
                    name,
                    "', which isn't one of the font's 'icons'");
            }
            set.standard_icon_codepoints[standard_icon] = icon->codepoint;
        }
    }

    font.path = get_manifest_file(entry, "font", dirs);
    if (entry["license"])
        font.license_path = get_manifest_file(entry, "license", dirs);

    set.fonts.push_back(std::move(font));
}

// Add the fonts that are listed in the manifest at `path` to `set`.
void
load_manifest(font_set& set, fs::path const& path, fs::path const& cache_dir)
{
    try
    {
        manifest_dirs const dirs{path.parent_path(), cache_dir};
        YAML::Node const manifest = YAML::LoadFile(path.string());
        if (!manifest.IsMap() || !manifest["fonts"].IsSequence())
            fail("a manifest must have a list of 'fonts'");
        for (YAML::Node const& entry : manifest["fonts"])
        {
            if (!entry.IsMap() || !entry["id"])
                fail("every font must have an 'id'");
            std::string const id = entry["id"].as<std::string>();
            try
            {
                load_font(set, entry, id, dirs);
            }
            catch (std::exception const& e)
            {
                fail("font '", id, "': ", e.what());
            }
        }
    }
    catch (std::exception const& e)
    {
        fail(path.string(), ": ", e.what());
    }
}

// VARIABLE FONTS

// variable axis of a font, as FreeType describes it
struct axis_info
{
    std::string name;
    double minimum;
    double maximum;
};

// value to give to an axis
struct axis_value
{
    // index of the axis
    size_t index;
    double value;
};

// Convert the name of an axis to a form that can be compared. FreeType gives
// the names of axes (e.g., "Optical Size"), but manifests normally use their
// tags (e.g., "opsz").
std::string
normalize_axis_name(std::string const& name)
{
    std::string normalized;
    for (char c : name)
    {
        if (c >= 'A' && c <= 'Z')
            normalized.push_back(char(c - 'A' + 'a'));
        else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
            normalized.push_back(c);
    }
    static std::unordered_map<std::string, std::string> const names_by_tag{
        {"wght", "weight"},
        {"wdth", "width"},
        {"opsz", "opticalsize"},
        {"slnt", "slant"},
        {"ital", "italic"}};
    auto const i = names_by_tag.find(normalized);
    return i != names_by_tag.end() ? i->second : normalized;
}

// Work out which of `axes` the settings in `settings` are for, and limit their
// values to what the axes allow.
std::vector<axis_value>
resolve_axes(
    std::vector<axis_setting> const& settings,
    std::vector<axis_info> const& axes)
{
    std::vector<axis_value> values;
    for (axis_setting const& setting : settings)
    {
        auto const axis = std::find_if(
            axes.begin(), axes.end(), [&](axis_info const& axis) {
                return normalize_axis_name(axis.name)
                    == normalize_axis_name(setting.tag);
            });
        if (axis == axes.end())
        {
            std::string available;
            for (axis_info const& a : axes)
                available += " '" + a.name + "'";
            fail(
                "unknown variable axis '",
                setting.tag,
                "' (available:",
                available,
                ")");
        }
        if (setting.value < axis->minimum || setting.value > axis->maximum)
        {
            fail(
                "the value of the variable axis '",
                setting.tag,
                "' must be from ",
                axis->minimum,
                " to ",
                axis->maximum);
        }
        values.push_back({size_t(axis - axes.begin()), setting.value});
    }
    return values;
}

// Apply `settings` to `face`. (msdfgen also has functions for this, but the
// axis names that `listFontVariationAxes` returns have already been freed.)
void
apply_axes(
    FT_Library freetype,
    FT_Face face,
    std::vector<axis_setting> const& settings)
{
    if (settings.empty())
        return;
    FT_MM_Var* description = nullptr;
    if (FT_Get_MM_Var(face, &description))
        fail("it has 'axes', but it isn't a variable font");
    std::vector<axis_info> infos;
    for (FT_UInt i = 0; i != description->num_axis; ++i)
    {
        FT_Var_Axis const& axis = description->axis[i];
        infos.push_back(
            {axis.name ? axis.name : "",
             double(axis.minimum) / 65536.0,
             double(axis.maximum) / 65536.0});
    }
    FT_Done_MM_Var(freetype, description);

    std::vector<FT_Fixed> coordinates(infos.size());
    if (FT_Get_Var_Design_Coordinates(
            face, FT_UInt(coordinates.size()), coordinates.data()))
    {
        fail("cannot get the values of the variable axes");
    }
    for (axis_value const& value : resolve_axes(settings, infos))
        coordinates[value.index] = FT_Fixed(value.value * 65536.0);
    if (FT_Set_Var_Design_Coordinates(
            face, FT_UInt(coordinates.size()), coordinates.data()))
    {
        fail("cannot set the variable axes");
    }
}

// THE ATLAS

// MSDF atlas and the measurements that go with it
struct font_atlas
{
    // glyphs of all of the fonts
    std::vector<msdf_atlas::GlyphGeometry> glyphs;
    // geometry of each font in the set - These point to `glyphs`.
    std::vector<msdf_atlas::FontGeometry> fonts;
    // height of a capital letter in each font, in ems
    std::vector<double> cap_heights;
    // size of the image, in pixels
    int width = 0;
    int height = 0;
    // size of an em, in pixels
    double em_size = 0;
    // range of distances that the image covers, in pixels
    double distance_range = 0;
    // compressed channels of the image (red, green and blue)
    std::array<std::vector<uint8_t>, 3> channels;

    font_atlas() = default;
    font_atlas(font_atlas const&) = delete;
    font_atlas&
    operator=(font_atlas const&) = delete;
};

// Get the height of a capital letter in `face`, in font units.
double
get_cap_height(FT_Face face)
{
    auto const* os2
        = static_cast<TT_OS2 const*>(FT_Get_Sfnt_Table(face, FT_SFNT_OS2));
    if (os2 && os2->sCapHeight != 0)
        return double(os2->sCapHeight);
    if (FT_Load_Char(face, 'H', FT_LOAD_NO_SCALE) == 0)
        return double(face->glyph->metrics.horiBearingY);
    return double(face->ascender);
}

// Load the glyphs and measurements of `font` into `atlas`.
void
load_font_geometry(
    font_atlas& atlas, font_entry const& font, FT_Library freetype)
{
    std::string const path = font.path.string();

    FT_Face face = nullptr;
    if (FT_New_Face(freetype, path.c_str(), 0, &face))
        fail("cannot load ", path);
    handle<FT_FaceRec_, FT_Done_Face> const face_owner(face);
    apply_axes(freetype, face, font.axes);

    // (This uses `face`, but it doesn't take ownership of it.)
    handle<msdfgen::FontHandle, msdfgen::destroyFont> const msdfgen_font(
        msdfgen::adoptFreetypeFont(face));
    if (!msdfgen_font)
        fail("cannot load ", path);

    msdf_atlas::Charset icon_charset;
    for (icon_entry const& icon : font.icons)
        icon_charset.add(icon.codepoint);
    msdf_atlas::FontGeometry geometry(&atlas.glyphs);
    int const glyph_count = geometry.loadCharset(
        msdfgen_font.get(),
        1.0,
        font.icons.empty() ? msdf_atlas::Charset::ASCII : icon_charset,
        true,
        true);
    if (glyph_count <= 0)
        fail("no glyphs were found in ", path);

    atlas.cap_heights.push_back(
        get_cap_height(face) * geometry.getGeometryScale());
    atlas.fonts.push_back(std::move(geometry));
}

// Compress one channel of the atlas image.
//
// The image has large regions of 0x00 and 0xff, with smooth transitions
// between them, so only those two values are run-length encoded. Each of them
// is followed by a byte that says how many times it's repeated. All other
// values are stored as they are. (`alia_font_atlas_decompress` reverses this.)
std::vector<uint8_t>
compress_channel(std::vector<uint8_t> const& channel)
{
    std::vector<uint8_t> compressed;
    for (size_t i = 0; i < channel.size();)
    {
        uint8_t const value = channel[i];
        size_t run = 1;
        compressed.push_back(value);
        if (value == 0x00 || value == 0xff)
        {
            while (run < 255 && i + run < channel.size()
                   && channel[i + run] == value)
            {
                ++run;
            }
            compressed.push_back(uint8_t(run));
        }
        i += run;
    }
    return compressed;
}

// Arrange the glyphs in `atlas` and generate its image.
void
generate_atlas_image(font_atlas& atlas)
{
    std::vector<msdf_atlas::GlyphGeometry>& glyphs = atlas.glyphs;

    msdf_atlas::TightAtlasPacker packer;
    packer.setDimensionsConstraint(
        msdf_atlas::DimensionsConstraint::MULTIPLE_OF_FOUR_SQUARE);
    packer.setSpacing(0);
    packer.setScale(48.0);
    packer.setPixelRange(msdfgen::Range(4.0));
    packer.setMiterLimit(1.0);
    packer.setOriginPixelAlignment(false, true);
    if (packer.pack(glyphs.data(), int(glyphs.size())) != 0)
        fail("cannot fit the glyphs in an atlas");
    packer.getDimensions(atlas.width, atlas.height);
    atlas.em_size = packer.getScale();
    msdfgen::Range const range = packer.getPixelRange();
    atlas.distance_range = range.upper - range.lower;

    // Assign the edges of each glyph to the channels of the distance field.
    // (The seeds are arbitrary, but they make the results repeatable.)
    unsigned long long seed = 0;
    for (msdf_atlas::GlyphGeometry& glyph : glyphs)
    {
        seed = seed * 6364136223846793005ull + 1442695040888963407ull;
        glyph.edgeColoring(msdfgen::edgeColoringInkTrap, 3.0, seed);
    }

    msdf_atlas::GeneratorAttributes attributes;
    attributes.config.overlapSupport = false;
    attributes.scanlinePass = true;
    msdf_atlas::ImmediateAtlasGenerator<
        float,
        3,
        msdf_atlas::msdfGenerator,
        msdf_atlas::BitmapAtlasStorage<float, 3>>
        generator(atlas.width, atlas.height);
    generator.setAttributes(attributes);
    generator.setThreadCount(1);
    generator.generate(glyphs.data(), int(glyphs.size()));
    msdfgen::BitmapConstRef<float, 3> const image = generator.atlasStorage();

    size_t const pixel_count = size_t(image.width) * size_t(image.height);
    for (size_t c = 0; c != atlas.channels.size(); ++c)
    {
        std::vector<uint8_t> channel(pixel_count);
        for (size_t i = 0; i != pixel_count; ++i)
        {
            float const value = std::clamp(image.pixels[i * 3 + c], 0.f, 1.f);
            channel[i] = uint8_t(value * 255.f + 0.5f);
        }
        atlas.channels[c] = compress_channel(channel);
    }
}

void
generate_atlas(font_atlas& atlas, font_set const& set)
{
    FT_Library freetype = nullptr;
    if (FT_Init_FreeType(&freetype))
        fail("cannot initialize FreeType");
    handle<FT_LibraryRec_, FT_Done_FreeType> const freetype_owner(freetype);

    for (font_entry const& font : set.fonts)
    {
        try
        {
            load_font_geometry(atlas, font, freetype);
        }
        catch (std::exception const& e)
        {
            fail("font '", font.id, "': ", e.what());
        }
    }
    generate_atlas_image(atlas);
}

// OUTPUT

// Write the font file for `font` to `path`: the font with only the glyphs for
// `codepoints` and with all of its variable axes pinned (to the values in the
// manifest, or else to their defaults).
void
write_font_file(
    fs::path const& path,
    font_entry const& font,
    std::vector<uint32_t> const& codepoints)
{
    handle<hb_blob_t, hb_blob_destroy> const source(
        hb_blob_create_from_file_or_fail(font.path.string().c_str()));
    if (!source)
        fail("cannot read ", font.path.string());
    handle<hb_face_t, hb_face_destroy> const face(
        hb_face_create(source.get(), 0));
    handle<hb_subset_input_t, hb_subset_input_destroy> const input(
        hb_subset_input_create_or_fail());
    if (!input)
        fail("cannot initialize HarfBuzz");

    for (uint32_t codepoint : codepoints)
        hb_set_add(hb_subset_input_unicode_set(input.get()), codepoint);

    // Every axis is pinned, so the result isn't a variable font at all.
    // (Browsers can't apply most axes to canvas text, so a variable font could
    // be measured differently than it's drawn.)
    if (hb_ot_var_has_data(face.get()))
    {
        bool pinned
            = hb_subset_input_pin_all_axes_to_default(input.get(), face.get());
        for (axis_setting const& axis : font.axes)
        {
            pinned = pinned
                  && hb_subset_input_pin_axis_location(
                         input.get(),
                         face.get(),
                         hb_tag_from_string(axis.tag.c_str(), -1),
                         float(axis.value));
        }
        if (!pinned)
            fail("cannot set the variable axes of the font file");
    }

    handle<hb_face_t, hb_face_destroy> const subset(
        hb_subset_or_fail(face.get(), input.get()));
    if (!subset)
        fail("cannot generate the font file");
    handle<hb_blob_t, hb_blob_destroy> const result(
        hb_face_reference_blob(subset.get()));
    unsigned size = 0;
    char const* const data = hb_blob_get_data(result.get(), &size);
    write_file(path, std::string(data, size));
}

// comment at the start of every generated file
char const* const generated_notice
    = "// This was generated by `alia_asset_builder`.\n\n";

// Generate the header that declares `set`, which is called `name`.
std::string
generate_header(font_set const& set, std::string const& name)
{
    std::ostringstream out;
    out << generated_notice << "#ifndef " << name << "_GENERATED_H\n#define "
        << name
        << "_GENERATED_H\n\n#include <alia/platform/fonts.h>\n\n"
           "ALIA_EXTERN_C_BEGIN\n\n"
           "extern alia_font_set const "
        << name << ";\n\n";

    out << "// index of each font in the set\nenum\n{\n";
    for (size_t i = 0; i != set.fonts.size(); ++i)
        out << "    " << name << "_" << set.fonts[i].id << " = " << i << ",\n";
    out << "};\n";

    for (font_entry const& font : set.fonts)
    {
        if (font.icons.empty())
            continue;
        out << "\n// codepoints of the icons in `" << font.id
            << "`\nenum\n{\n";
        for (icon_entry const& icon : font.icons)
        {
            out << "    " << name << "_" << font.id << "_icon_"
                << icon.identifier << " = " << icon.codepoint << ",\n";
        }
        out << "};\n";
    }

    out << "\nALIA_EXTERN_C_END\n\n#endif\n";
    return out.str();
}

// Write checks that `names` matches the enum that it's for, whose number of
// enumerators is called `count_name`.
template<size_t Count>
void
write_enum_checks(
    std::ostream& out, enum_name const (&names)[Count], char const* count_name)
{
    for (size_t i = 0; i != Count; ++i)
    {
        out << "static_assert(" << names[i].enumerator << " == " << i
            << ");\n";
    }
    out << "static_assert(" << count_name << " == " << Count << ");\n";
}

// Generate the source file that defines `set`, which is called `name`.
std::string
generate_source(font_set const& set, std::string const& name)
{
    std::ostringstream out;
    out << generated_notice << "#include \"" << name << ".h\"\n\n";

    out << "// The arrays below are in the order of these enums.\n";
    write_enum_checks(out, typeface_roles, "ALIA_SHELL_TYPEFACE_ROLE_COUNT");
    write_enum_checks(out, standard_icons, "ALIA_STANDARD_ICON_COUNT");

    out << "\n#if ALIA_FONT_SET_HAS_ATLAS\n"
           "extern \"C\" alia_font_atlas const "
        << name << "_atlas;\n#endif\n\n";

    out << "static alia_font_info const fonts[] = {\n";
    for (font_entry const& font : set.fonts)
    {
        out << "    {\"" << font.id << "\", \"" << font.family << "\", "
            << font.weight << ", " << (font.icons.empty() ? "false" : "true")
            << "},\n";
    }
    out << "};\n\n";

    out << "alia_font_set const " << name << " = {\n    fonts,\n    "
        << set.fonts.size() << ",\n    {";
    char const* separator = "";
    for (int font : set.role_fonts)
    {
        out << separator;
        if (font < 0)
            out << "ALIA_FONT_NONE";
        else
            out << font;
        separator = ", ";
    }
    out << "},\n    {";
    separator = "";
    for (uint32_t codepoint : set.standard_icon_codepoints)
    {
        out << separator << codepoint;
        separator = ", ";
    }
    out << "},\n#if ALIA_FONT_SET_HAS_ATLAS\n    &" << name
        << "_atlas,\n#else\n    nullptr,\n#endif\n"
           "#if ALIA_FONT_SET_HAS_FILES\n    \"fonts/\",\n#else\n"
           "    nullptr,\n#endif\n};\n";
    return out.str();
}

// Write the glyphs of a font as an array called `<id>_glyphs`.
void
write_glyphs(
    std::ostream& out,
    std::string const& id,
    msdf_atlas::FontGeometry const& font)
{
    out << "alia_msdf_glyph const " << id << "_glyphs[] = {\n";
    for (msdf_atlas::GlyphGeometry const& glyph : font.getGlyphs())
    {
        // bounds of the glyph relative to its origin and within the atlas -
        // Each one is given as the left, bottom, right and top.
        double plane[4];
        double image[4];
        glyph.getQuadPlaneBounds(plane[0], plane[1], plane[2], plane[3]);
        glyph.getQuadAtlasBounds(image[0], image[1], image[2], image[3]);
        out << "    { " << glyph.getCodepoint() << "u, "
            << float(glyph.getAdvance()) << "f, "
            << (glyph.isWhitespace() ? 0 : 1);
        for (double x : plane)
            out << ", " << float(x) << "f";
        for (double x : image)
            out << ", " << float(x) << "f";
        out << " },\n";
    }
    out << "};\n\n";
}

// Write the kerning pairs of a font as an array called `<id>_kerning_pairs`.
// (If there aren't any, there's no array.) Return the number of pairs.
size_t
write_kerning_pairs(
    std::ostream& out,
    std::string const& id,
    msdf_atlas::FontGeometry const& font)
{
    std::string pairs;
    size_t count = 0;
    for (auto const& [indices, adjustment] : font.getKerning())
    {
        // msdf-atlas-gen identifies the glyphs by index, but the text engine
        // identifies them by codepoint.
        msdf_atlas::GlyphGeometry const* const left
            = font.getGlyph(msdfgen::GlyphIndex(indices.first));
        msdf_atlas::GlyphGeometry const* const right
            = font.getGlyph(msdfgen::GlyphIndex(indices.second));
        if (!left || !right)
            continue;
        pairs += "    { " + std::to_string(left->getCodepoint()) + "u, "
               + std::to_string(right->getCodepoint()) + "u, "
               + std::to_string(float(adjustment)) + "f },\n";
        ++count;
    }
    if (count != 0)
    {
        out << "alia_msdf_kerning_pair const " << id
            << "_kerning_pairs[] = {\n"
            << pairs << "};\n\n";
    }
    return count;
}

// Write `data` as an array called `name`.
void
write_byte_array(
    std::ostream& out, char const* name, std::vector<uint8_t> const& data)
{
    static char const digits[] = "0123456789abcdef";
    out << "uint8_t const " << name << "[] = {";
    for (size_t i = 0; i != data.size(); ++i)
    {
        out << (i % 12 == 0 ? "\n    " : " ") << "0x" << digits[data[i] >> 4]
            << digits[data[i] & 0xf] << ",";
    }
    out << "\n};\n\n";
}

// Generate the source file that defines `atlas`, which is for the font set
// `set`, called `name`.
std::string
generate_atlas_source(
    font_atlas const& atlas, font_set const& set, std::string const& name)
{
    std::ostringstream out;
    // Always write a decimal point, so that `f` can follow it.
    out << std::showpoint;
    out << generated_notice
        << "#include <alia/platform/fonts.h>\n\nnamespace {\n\n";

    std::vector<size_t> kerning_pair_counts;
    for (size_t i = 0; i != set.fonts.size(); ++i)
    {
        write_glyphs(out, set.fonts[i].id, atlas.fonts[i]);
        kerning_pair_counts.push_back(
            write_kerning_pairs(out, set.fonts[i].id, atlas.fonts[i]));
    }

    out << "alia_msdf_font_description const fonts[] = {\n";
    for (size_t i = 0; i != set.fonts.size(); ++i)
    {
        std::string const& id = set.fonts[i].id;
        msdf_atlas::FontGeometry const& font = atlas.fonts[i];
        msdfgen::FontMetrics const& metrics = font.getMetrics();
        // (The range's own `size` counts the glyphs of every font.)
        auto const glyphs = font.getGlyphs();
        auto const glyph_count = glyphs.end() - glyphs.begin();
        size_t const kerning_pair_count = kerning_pair_counts[i];
        out << "    { {" << float(metrics.emSize) << "f, "
            << float(metrics.lineHeight) << "f, " << float(metrics.ascenderY)
            << "f, " << float(metrics.descenderY) << "f, "
            << float(metrics.underlineY) << "f, "
            << float(metrics.underlineThickness) << "f, "
            << float(atlas.cap_heights[i]) << "f}, {"
            << float(atlas.distance_range) << "f, 0.f, "
            << float(atlas.em_size) << "f, " << float(atlas.width) << "f, "
            << float(atlas.height) << "f}, " << id << "_glyphs, "
            << glyph_count << ", "
            << (kerning_pair_count ? id + "_kerning_pairs" : "nullptr") << ", "
            << kerning_pair_count << " },\n";
    }
    out << "};\n\n";

    write_byte_array(out, "red", atlas.channels[0]);
    write_byte_array(out, "green", atlas.channels[1]);
    write_byte_array(out, "blue", atlas.channels[2]);

    out << "} // namespace\n\nextern \"C\" alia_font_atlas const " << name
        << "_atlas;\nalia_font_atlas const " << name
        << "_atlas = {\n    fonts,\n    " << atlas.width << ",\n    "
        << atlas.height
        << ",\n    {red, green, blue},\n"
           "    {sizeof(red), sizeof(green), sizeof(blue)},\n};\n";
    return out.str();
}

// Generate all of the files for `set`, which is called `name`.
void
write_font_set(
    fs::path const& out_dir, font_set const& set, std::string const& name)
{
    font_atlas atlas;
    generate_atlas(atlas, set);

    fs::path const file_dir = out_dir / "files";
    fs::path const license_dir = out_dir / "licenses";
    fs::create_directories(file_dir);
    fs::create_directories(license_dir);

    for (size_t i = 0; i != set.fonts.size(); ++i)
    {
        font_entry const& font = set.fonts[i];
        // Give the font file the same glyphs as the atlas.
        std::vector<uint32_t> codepoints;
        for (msdf_atlas::GlyphGeometry const& g : atlas.fonts[i].getGlyphs())
            codepoints.push_back(g.getCodepoint());
        write_font_file(file_dir / (font.id + ".ttf"), font, codepoints);
        if (!font.license_path.empty())
        {
            fs::copy_file(
                font.license_path,
                license_dir / (font.id + ".txt"),
                fs::copy_options::overwrite_existing);
        }
    }

    write_file(out_dir / (name + ".h"), generate_header(set, name));
    write_file(out_dir / (name + ".cpp"), generate_source(set, name));
    write_file(
        out_dir / (name + "_atlas.cpp"),
        generate_atlas_source(atlas, set, name));

    fprintf(
        stderr,
        "Wrote font set %s to %s (atlas: %dx%d, %zu bytes compressed)\n",
        name.c_str(),
        out_dir.string().c_str(),
        atlas.width,
        atlas.height,
        atlas.channels[0].size() + atlas.channels[1].size()
            + atlas.channels[2].size());
}

// THE COMMAND LINE

struct command_line
{
    std::vector<fs::path> manifests;
    std::string name;
    fs::path out_dir;
    fs::path cache_dir = fs::temp_directory_path() / "alia_font_cache";
};

command_line
parse_command_line(int argc, char const* const* argv)
{
    command_line command;
    for (int i = 1; i < argc; ++i)
    {
        std::string const argument = argv[i];
        if (argument.rfind("--", 0) != 0)
        {
            command.manifests.push_back(argument);
            continue;
        }
        if (i + 1 == argc)
            fail("missing value for ", argument);
        char const* const value = argv[++i];
        if (argument == "--name")
            command.name = value;
        else if (argument == "--out-dir")
            command.out_dir = value;
        else if (argument == "--cache-dir")
            command.cache_dir = value;
        else
            fail("unknown option: ", argument);
    }
    if (command.manifests.empty() || command.name.empty()
        || command.out_dir.empty())
    {
        fail(
            "usage: alia_asset_builder <manifest.yaml>... --name <name> "
            "--out-dir <dir> [--cache-dir <dir>]");
    }
    if (!is_valid_c_identifier(command.name))
        fail("the name of a font set must be a valid C identifier");
    return command;
}

} // namespace

int
main(int argc, char const* const* argv)
{
    try
    {
        command_line const command = parse_command_line(argc, argv);
        if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK)
            fail("cannot initialize libcurl");

        font_set set;
        for (fs::path const& manifest : command.manifests)
            load_manifest(set, manifest, command.cache_dir);
        if (set.fonts.empty())
            fail("there are no fonts in the manifests");

        write_font_set(command.out_dir, set, command.name);
        return 0;
    }
    catch (std::exception const& e)
    {
        fprintf(stderr, "alia_asset_builder: %s\n", e.what());
        return 1;
    }
}
