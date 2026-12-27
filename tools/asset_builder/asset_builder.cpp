// This is a tool that generates font sets (see `alia/platform/fonts.h`).
//
// Usage: alia_asset_builder <manifest.yaml>... --name <name> --out-dir <dir>
// [--cache-dir <dir>] [--characters <set>]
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
//   to their defaults). The atlas is generated from these files, so text looks
//   the same either way.
//
// - `licenses/<font ID>.txt` is the license of the font, if the manifest gives
//   one (as `license`). It should go wherever the font goes.
//
// Text fonts get the glyphs for a set of characters, which is either `ascii`
// (printable ASCII) or `latin` (which adds the accented letters and
// punctuation that Western European languages use). A font's manifest entry
// can choose one with `characters`. The ones that don't get the set that's
// given on the command line, or `latin` if there isn't one.
//
// Digits that all have the same width make columns of numbers line up. Some
// fonts have them by default, and some have them as an alternative. For the
// latter, `tabular_digits: true` in the manifest entry makes those the font's
// digits.
//
// Icon fonts (the ones with a list of `icons` in the manifest) only get the
// glyphs for those icons, whose codepoints are looked up in a `.codepoints`
// file, as Google publishes for its icon fonts.
//
// Optional ligatures (and other optional substitutions that depend on the
// neighboring characters) are left out of the font files. The MSDF text engine
// looks up the glyph for each character on its own, so it can't apply them. If
// browsers did, text would look different on DOM surfaces. If a font has
// substitutions that are required, they're kept, but there's a warning.

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// msdfgen only declares the functions that use FreeType's types if FreeType
// has already been included.
#include <ft2build.h>
#include FT_FREETYPE_H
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

#include <hb-ot.h>
#include <hb-subset.h>
#include <hb.h>

#include "atlas_format.hpp"

namespace fs = std::filesystem;
namespace atlas_format = alia::atlas_format;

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
    {"text", "ALIA_SHELL_TYPEFACE_TEXT"},
    {"strong", "ALIA_SHELL_TYPEFACE_STRONG"},
    {"heading", "ALIA_SHELL_TYPEFACE_HEADING"},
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
    // tag of the axis (e.g., "wght")
    std::string tag;
    double value;
};

// range of codepoints, including both ends
struct codepoint_range
{
    uint32_t first;
    uint32_t last;
};

constexpr codepoint_range ascii_ranges[] = {{0x20, 0x7e}};

// These are the printable characters of Windows-1252.
constexpr codepoint_range latin_ranges[] = {
    {0x20, 0x7e},
    // Latin-1, without the soft hyphen (0xad), which is normally invisible
    {0xa0, 0xac},
    {0xae, 0xff},
    // letters that Latin-1 is missing (e.g., for French and Finnish)
    {0x152, 0x153},
    {0x160, 0x161},
    {0x178, 0x178},
    {0x17d, 0x17e},
    {0x192, 0x192},
    // spacing accents
    {0x2c6, 0x2c6},
    {0x2dc, 0x2dc},
    // dashes, curly quotes and other punctuation
    {0x2013, 0x2014},
    {0x2018, 0x201a},
    {0x201c, 0x201e},
    {0x2020, 0x2022},
    {0x2026, 0x2026},
    {0x2030, 0x2030},
    {0x2039, 0x203a},
    // the euro and trademark signs
    {0x20ac, 0x20ac},
    {0x2122, 0x2122},
};

// Get the codepoints in the character set called `name`.
std::vector<uint32_t>
get_character_set(std::string const& name)
{
    std::vector<uint32_t> codepoints;
    auto add_ranges = [&](auto const& ranges) {
        for (codepoint_range const& range : ranges)
        {
            for (uint32_t c = range.first; c <= range.last; ++c)
                codepoints.push_back(c);
        }
    };
    if (name == "ascii")
        add_ranges(ascii_ranges);
    else if (name == "latin")
        add_ranges(latin_ranges);
    else
        fail("unknown character set '", name, "'");
    return codepoints;
}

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
    // whether to use the font's alternative digits that all have the same
    // width
    bool tabular_digits = false;
    // icons that the font provides - This is empty for a text font.
    std::vector<icon_entry> icons;
    // codepoints of all of the characters (or icons) that the font should have
    std::vector<uint32_t> codepoints;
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

// Check if a failed download might work if it's tried again.
bool
is_temporary_error(CURLcode result, long status)
{
    switch (result)
    {
        case CURLE_OK:
            // too many requests, or a problem with the server
            return status == 408 || status == 429 || status == 500
                || status == 502 || status == 503 || status == 504;
        case CURLE_COULDNT_RESOLVE_HOST:
        case CURLE_COULDNT_CONNECT:
        case CURLE_SSL_CONNECT_ERROR:
        case CURLE_OPERATION_TIMEDOUT:
        case CURLE_SEND_ERROR:
        case CURLE_RECV_ERROR:
        case CURLE_GOT_NOTHING:
        case CURLE_PARTIAL_FILE:
        case CURLE_HTTP2:
        case CURLE_HTTP2_STREAM:
            return true;
        default:
            return false;
    }
}

// Download the file at `url` to `path`, replacing it if it exists. If that
// fails because of what looks like a temporary problem with the network or the
// server, try again a few times.
void
download(std::string const& url, fs::path const& path)
{
    fprintf(stderr, "Downloading %s\n", url.c_str());

    int const max_attempts = 5;
    // time to wait before the next attempt - This doubles each time.
    std::chrono::seconds delay(1);
    for (int attempt = 1;; ++attempt)
    {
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
        // Give up on connections that take over 30 seconds to make, or that
        // go that long without receiving anything.
        curl_easy_setopt(curl.get(), CURLOPT_CONNECTTIMEOUT, 30L);
        curl_easy_setopt(curl.get(), CURLOPT_LOW_SPEED_LIMIT, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_LOW_SPEED_TIME, 30L);

        CURLcode const result = curl_easy_perform(curl.get());
        long status = 0;
        curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &status);
        if (result == CURLE_OK && status >= 200 && status < 300)
        {
            // Closing the file flushes it, so this can fail (e.g., on a full
            // disk).
            file.close();
            if (!file)
                fail("cannot write ", path.string());
            return;
        }

        std::string const error
            = result != CURLE_OK ? curl_easy_strerror(result)
                                 : "HTTP status " + std::to_string(status);
        if (attempt == max_attempts || !is_temporary_error(result, status))
            fail("cannot download ", url, ": ", error);
        fprintf(
            stderr,
            "The download failed (%s). Trying again in %d s...\n",
            error.c_str(),
            int(delay.count()));
        std::this_thread::sleep_for(delay);
        delay *= 2;
    }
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

// options for loading manifests, from the command line
struct manifest_options
{
    fs::path cache_dir;
    // character set for text fonts that don't choose one
    std::string characters;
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
// `set`. `id` is its ID, and `default_characters` is the character set that it
// gets if it's a text font that doesn't choose one.
void
load_font(
    font_set& set,
    YAML::Node const& entry,
    std::string const& id,
    manifest_dirs const& dirs,
    std::string const& default_characters)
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

    if (entry["tabular_digits"])
        font.tabular_digits = entry["tabular_digits"].as<bool>();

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
    if (font.icons.empty())
    {
        font.codepoints = get_character_set(
            entry["characters"] ? entry["characters"].as<std::string>()
                                : default_characters);
    }
    else
    {
        if (entry["characters"])
            fail("a font can't have both 'icons' and 'characters'");
        if (font.tabular_digits)
            fail("a font can't have both 'icons' and 'tabular_digits'");
        for (icon_entry const& icon : font.icons)
            font.codepoints.push_back(icon.codepoint);
    }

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
load_manifest(
    font_set& set, fs::path const& path, manifest_options const& options)
{
    try
    {
        manifest_dirs const dirs{path.parent_path(), options.cache_dir};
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
                load_font(set, entry, id, dirs, options.characters);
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

// FONT FILES

// Convert an axis tag to a string.
std::string
tag_to_string(hb_tag_t tag)
{
    char string[4];
    hb_tag_to_string(tag, string);
    std::string const name(string, 4);
    return name.substr(0, name.find_last_not_of(' ') + 1);
}

// Tell `input` to pin all of the variable axes of `face`, so that the result
// isn't a variable font at all. They're pinned to the values in `settings`, or
// else to their defaults.
//
// (Browsers can't apply most axes to canvas text, so text in a variable font
// could be measured differently than it's drawn.)
void
pin_axes(
    hb_subset_input_t* input,
    hb_face_t* face,
    std::vector<axis_setting> const& settings)
{
    if (!hb_ot_var_has_data(face))
    {
        if (!settings.empty())
            fail("it has 'axes', but it isn't a variable font");
        return;
    }

    bool pinned = hb_subset_input_pin_all_axes_to_default(input, face);
    for (axis_setting const& setting : settings)
    {
        hb_tag_t const tag = hb_tag_from_string(setting.tag.c_str(), -1);
        hb_ot_var_axis_info_t axis;
        if (setting.tag.size() > 4
            || !hb_ot_var_find_axis_info(face, tag, &axis))
        {
            std::vector<hb_ot_var_axis_info_t> axes(
                hb_ot_var_get_axis_count(face));
            unsigned count = unsigned(axes.size());
            hb_ot_var_get_axis_infos(face, 0, &count, axes.data());
            std::string available;
            for (hb_ot_var_axis_info_t const& a : axes)
                available += " '" + tag_to_string(a.tag) + "'";
            fail(
                "unknown variable axis '",
                setting.tag,
                "' (available:",
                available,
                ")");
        }
        if (setting.value < axis.min_value || setting.value > axis.max_value)
        {
            fail(
                "the value of the variable axis '",
                setting.tag,
                "' must be from ",
                axis.min_value,
                " to ",
                axis.max_value);
        }
        pinned = pinned
              && hb_subset_input_pin_axis_location(
                     input, face, tag, float(setting.value));
    }
    if (!pinned)
        fail("cannot set the variable axes");
}

// Report any of the characters in `font` that `face` doesn't have. This isn't
// an error, since text engines can handle missing characters.
void
report_missing_characters(font_entry const& font, hb_face_t* face)
{
    handle<hb_set_t, hb_set_destroy> const available(hb_set_create());
    hb_face_collect_unicodes(face, available.get());
    std::ostringstream missing;
    for (uint32_t c : font.codepoints)
    {
        if (!hb_set_has(available.get(), c))
            missing << " U+" << std::hex << std::uppercase << c;
    }
    if (!missing.str().empty())
    {
        fprintf(
            stderr,
            "warning: font '%s' doesn't have these characters:%s\n",
            font.id.c_str(),
            missing.str().c_str());
    }
}

// Get the glyph that `font` uses for the digit `codepoint` when its tabular
// digits are turned on.
hb_codepoint_t
get_tabular_digit(hb_font_t* font, uint32_t codepoint)
{
    handle<hb_buffer_t, hb_buffer_destroy> const buffer(hb_buffer_create());
    hb_buffer_add(buffer.get(), codepoint, 0);
    hb_buffer_set_content_type(buffer.get(), HB_BUFFER_CONTENT_TYPE_UNICODE);
    hb_buffer_set_direction(buffer.get(), HB_DIRECTION_LTR);
    hb_buffer_set_script(buffer.get(), HB_SCRIPT_LATIN);
    hb_buffer_set_language(buffer.get(), hb_language_from_string("en", -1));
    hb_feature_t const feature
        = {HB_TAG('t', 'n', 'u', 'm'),
           1,
           HB_FEATURE_GLOBAL_START,
           HB_FEATURE_GLOBAL_END};
    hb_shape(font, buffer.get(), &feature, 1);
    unsigned count = 0;
    hb_glyph_info_t const* const glyphs
        = hb_buffer_get_glyph_infos(buffer.get(), &count);
    if (count != 1)
        fail("the font's tabular digits aren't single glyphs");
    return glyphs[0].codepoint;
}

// Make a `cmap` table (which maps characters to glyphs) from `glyphs`, which
// is a list of codepoints and their glyphs, in order.
std::string
make_cmap(std::vector<std::pair<uint32_t, hb_codepoint_t>> const& glyphs)
{
    std::string table;
    auto write = [&](size_t value) {
        table.push_back(char(value >> 8 & 0xff));
        table.push_back(char(value & 0xff));
    };

    // The table has a single subtable, which is listed as both Unicode and
    // Windows Unicode.
    write(0);
    write(2);
    size_t const subtable_offset = 4 + 2 * 8;
    for (auto const& [platform, encoding] : {std::pair(0, 3), std::pair(3, 1)})
    {
        write(size_t(platform));
        write(size_t(encoding));
        write(0);
        write(subtable_offset);
    }

    // The subtable is in format 4, which consists of ranges of characters.
    // This uses a range for each character, plus one that ends the list.
    size_t const count = glyphs.size() + 1;
    size_t entry_selector = 0;
    while ((size_t(2) << entry_selector) <= count)
        ++entry_selector;
    size_t const search_range = size_t(2) << entry_selector;
    write(4);
    write(16 + count * 8);
    write(0);
    write(count * 2);
    write(search_range);
    write(entry_selector);
    write(count * 2 - search_range);
    // last character of each range
    for (auto const& [codepoint, glyph] : glyphs)
        write(codepoint);
    write(0xffff);
    write(0);
    // first character of each range
    for (auto const& [codepoint, glyph] : glyphs)
        write(codepoint);
    write(0xffff);
    // difference between the glyph and the character (modulo 65536)
    for (auto const& [codepoint, glyph] : glyphs)
        write(size_t(glyph - codepoint) & 0xffff);
    write(1);
    // offsets into a list of glyphs, which isn't used
    for (size_t i = 0; i != count; ++i)
        write(0);
    return table;
}

// Make a version of `face` (the font described by `entry`) whose digits are
// its tabular ones. It only has the characters that `entry` needs.
//
// This only applies the font's tabular feature to the digits themselves, since
// some fonts (e.g., Inter) also use it to change the widths of spaces and
// punctuation, which wouldn't suit ordinary text.
handle<hb_face_t, hb_face_destroy>
make_tabular_face(font_entry const& entry, hb_face_t* face)
{
    handle<hb_font_t, hb_font_destroy> const font(hb_font_create(face));
    std::vector<uint32_t> codepoints = entry.codepoints;
    std::sort(codepoints.begin(), codepoints.end());

    std::vector<std::pair<uint32_t, hb_codepoint_t>> glyphs;
    hb_position_t digit_width = -1;
    for (uint32_t c : codepoints)
    {
        // This limit comes from the format that `make_cmap` uses.
        if (c >= 0xffff)
            fail("'tabular_digits' only supports characters below U+FFFF");
        hb_codepoint_t glyph = 0;
        if (!hb_font_get_nominal_glyph(font.get(), c, &glyph))
            continue;
        if (c >= '0' && c <= '9')
        {
            glyph = get_tabular_digit(font.get(), c);
            hb_position_t const width
                = hb_font_get_glyph_h_advance(font.get(), glyph);
            if (digit_width < 0)
                digit_width = width;
            if (width != digit_width)
                fail("the font doesn't have tabular digits");
        }
        glyphs.emplace_back(c, glyph);
    }

    handle<hb_face_t, hb_face_destroy> result(hb_face_builder_create());
    auto add_table = [&](hb_tag_t tag, hb_blob_t* blob) {
        if (!hb_face_builder_add_table(result.get(), tag, blob))
            fail("cannot change the font's digits");
    };
    unsigned const table_count
        = hb_face_get_table_tags(face, 0, nullptr, nullptr);
    std::vector<hb_tag_t> tags(table_count);
    unsigned count = table_count;
    hb_face_get_table_tags(face, 0, &count, tags.data());
    for (hb_tag_t tag : tags)
    {
        if (tag == HB_TAG('c', 'm', 'a', 'p'))
            continue;
        handle<hb_blob_t, hb_blob_destroy> const table(
            hb_face_reference_table(face, tag));
        add_table(tag, table.get());
    }
    std::string const cmap = make_cmap(glyphs);
    handle<hb_blob_t, hb_blob_destroy> const cmap_blob(hb_blob_create(
        cmap.data(),
        unsigned(cmap.size()),
        HB_MEMORY_MODE_DUPLICATE,
        nullptr,
        nullptr));
    add_table(HB_TAG('c', 'm', 'a', 'p'), cmap_blob.get());
    return result;
}

// Generate the font file for `font`, which only has the glyphs that the font
// set needs. Return its contents.
std::string
generate_font_file(font_entry const& font)
{
    handle<hb_blob_t, hb_blob_destroy> const source(
        hb_blob_create_from_file_or_fail(font.path.string().c_str()));
    if (!source)
        fail("cannot read ", font.path.string());
    handle<hb_face_t, hb_face_destroy> face(hb_face_create(source.get(), 0));
    if (hb_face_get_glyph_count(face.get()) == 0)
        fail(font.path.string(), " isn't a font");
    report_missing_characters(font, face.get());
    if (font.tabular_digits)
        face = make_tabular_face(font, face.get());

    handle<hb_subset_input_t, hb_subset_input_destroy> const input(
        hb_subset_input_create_or_fail());
    if (!input)
        fail("cannot initialize HarfBuzz");
    hb_set_t* const codepoints = hb_subset_input_unicode_set(input.get());
    for (uint32_t c : font.codepoints)
        hb_set_add(codepoints, c);
    // Leave out the optional features that would replace the characters with
    // other glyphs (e.g., ligatures).
    hb_set_t* const features
        = hb_subset_input_set(input.get(), HB_SUBSET_SETS_LAYOUT_FEATURE_TAG);
    for (char const* tag : {"liga", "clig", "calt"})
        hb_set_del(features, hb_tag_from_string(tag, -1));
    pin_axes(input.get(), face.get(), font.axes);

    handle<hb_face_t, hb_face_destroy> const subset(
        hb_subset_or_fail(face.get(), input.get()));
    if (!subset)
        fail("cannot generate the font file");
    handle<hb_blob_t, hb_blob_destroy> const result(
        hb_face_reference_blob(subset.get()));
    unsigned size = 0;
    char const* const data = hb_blob_get_data(result.get(), &size);
    return std::string(data, size);
}

// kerning of a font, in the form that text engines take it (see
// `alia_msdf_font_description`)
struct kerning_table
{
    // row and column for each character
    std::unordered_map<uint32_t, size_t> rows;
    std::unordered_map<uint32_t, size_t> columns;
    size_t column_count = 0;
    // changes in the space between characters, in font units - This is empty
    // if the font has no kerning.
    std::vector<int> values;
    int units_per_em = 1;
};

// Make a table from the kerning between all pairs of characters in
// `codepoints`. `values` has a row for each one as the left character, with a
// column for each one as the right character.
//
// Many characters kern the same way (e.g., "A" with and without an accent), so
// this combines the rows that are the same, along with the columns that are.
kerning_table
make_kerning_table(
    std::vector<uint32_t> const& codepoints,
    std::vector<std::vector<int>> const& values,
    int units_per_em)
{
    size_t const count = codepoints.size();
    kerning_table table;
    table.units_per_em = units_per_em;

    // indices of the characters whose row (or column) represents each group
    std::vector<size_t> rows;
    std::vector<size_t> columns;
    std::map<std::vector<int>, size_t> known_rows;
    std::map<std::vector<int>, size_t> known_columns;
    for (size_t i = 0; i != count; ++i)
    {
        auto const [row, is_new_row]
            = known_rows.emplace(values[i], rows.size());
        if (is_new_row)
            rows.push_back(i);
        table.rows[codepoints[i]] = row->second;

        std::vector<int> column_values(count);
        for (size_t j = 0; j != count; ++j)
            column_values[j] = values[j][i];
        auto const [column, is_new_column]
            = known_columns.emplace(std::move(column_values), columns.size());
        if (is_new_column)
            columns.push_back(i);
        table.columns[codepoints[i]] = column->second;
    }

    table.column_count = columns.size();
    for (size_t row : rows)
    {
        for (size_t column : columns)
        {
            int const value = values[row][column];
            if (value < INT16_MIN || value > INT16_MAX)
                fail("the font's kerning is too large");
            table.values.push_back(value);
        }
    }
    if (std::all_of(table.values.begin(), table.values.end(), [](int value) {
            return value == 0;
        }))
    {
        return kerning_table();
    }
    return table;
}

// Get the kerning between all of the characters in the text font `entry`,
// given the contents of its generated file.
//
// Fonts have complicated ways of specifying this, so rather than reading it
// from the font, this measures how far apart HarfBuzz puts each pair of
// characters. Browsers use HarfBuzz too (or something that's equivalent), so
// this is the same kerning that they apply to text in the same file.
//
// This also reports any pairs that HarfBuzz draws with other glyphs. The
// optional substitutions have been removed from the file, so these are ones
// that the font considers necessary (e.g., required ligatures). This isn't an
// error, since the text is probably still readable without them.
kerning_table
measure_kerning(font_entry const& entry, std::string const& font_file)
{
    handle<hb_blob_t, hb_blob_destroy> const blob(hb_blob_create(
        font_file.data(),
        unsigned(font_file.size()),
        HB_MEMORY_MODE_READONLY,
        nullptr,
        nullptr));
    handle<hb_face_t, hb_face_destroy> const face(
        hb_face_create(blob.get(), 0));
    handle<hb_font_t, hb_font_destroy> const font(hb_font_create(face.get()));
    handle<hb_buffer_t, hb_buffer_destroy> const buffer(hb_buffer_create());

    // Measure the width of `left` followed by `right` in font units, with or
    // without kerning.
    auto measure = [&](uint32_t left, uint32_t right, bool kerning) {
        hb_feature_t const feature
            = {HB_TAG('k', 'e', 'r', 'n'),
               kerning,
               HB_FEATURE_GLOBAL_START,
               HB_FEATURE_GLOBAL_END};
        hb_buffer_clear_contents(buffer.get());
        hb_buffer_add(buffer.get(), left, 0);
        hb_buffer_add(buffer.get(), right, 1);
        hb_buffer_set_content_type(
            buffer.get(), HB_BUFFER_CONTENT_TYPE_UNICODE);
        hb_buffer_set_direction(buffer.get(), HB_DIRECTION_LTR);
        hb_buffer_set_script(buffer.get(), HB_SCRIPT_LATIN);
        hb_buffer_set_language(
            buffer.get(), hb_language_from_string("en", -1));
        hb_shape(font.get(), buffer.get(), &feature, 1);

        unsigned count = 0;
        hb_glyph_position_t const* const positions
            = hb_buffer_get_glyph_positions(buffer.get(), &count);
        int width = 0;
        for (unsigned i = 0; i != count; ++i)
            width += positions[i].x_advance;
        return width;
    };

    // Check if the pair that was just measured has the normal glyphs for
    // `left` and `right`.
    auto has_normal_glyphs = [&](uint32_t left, uint32_t right) {
        unsigned count = 0;
        hb_glyph_info_t const* const glyphs
            = hb_buffer_get_glyph_infos(buffer.get(), &count);
        // Missing characters are glyph 0.
        hb_codepoint_t left_glyph = 0;
        hb_codepoint_t right_glyph = 0;
        hb_font_get_nominal_glyph(font.get(), left, &left_glyph);
        hb_font_get_nominal_glyph(font.get(), right, &right_glyph);
        return count == 2 && glyphs[0].codepoint == left_glyph
            && glyphs[1].codepoint == right_glyph;
    };

    // This leaves out spaces, since text engines measure words separately (as
    // does the browser's canvas, which the DOM text engine measures with).
    size_t const character_count = entry.codepoints.size();
    std::vector<std::vector<int>> values(
        character_count, std::vector<int>(character_count));
    int substituted_count = 0;
    // first pair that's drawn with other glyphs
    uint32_t substituted_left = 0;
    uint32_t substituted_right = 0;
    for (size_t i = 0; i != character_count; ++i)
    {
        for (size_t j = 0; j != character_count; ++j)
        {
            uint32_t const left = entry.codepoints[i];
            uint32_t const right = entry.codepoints[j];
            if (left == ' ' || right == ' ')
                continue;
            int const width = measure(left, right, true);
            if (!has_normal_glyphs(left, right) && substituted_count++ == 0)
            {
                substituted_left = left;
                substituted_right = right;
            }
            values[i][j] = width - measure(left, right, false);
        }
    }
    if (substituted_count != 0)
    {
        fprintf(
            stderr,
            "warning: font '%s' requires ligatures or other substitutions, "
            "which the MSDF text engine doesn't support (pairs of characters "
            "affected: %d, starting with U+%04X U+%04X)\n",
            entry.id.c_str(),
            substituted_count,
            unsigned(substituted_left),
            unsigned(substituted_right));
    }
    return make_kerning_table(
        entry.codepoints, values, int(hb_face_get_upem(face.get())));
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
    std::vector<kerning_table> kerning;
    // size of the image, in pixels
    int width = 0;
    int height = 0;
    // size of an em, in pixels
    double em_size = 0;
    // range of distances that the image covers, in pixels
    double distance_range = 0;
    // compressed image
    std::vector<uint8_t> image;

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

// Load the glyphs and measurements of `font` into `atlas`. `file` has the
// contents of its font file.
void
load_font_geometry(
    font_atlas& atlas,
    font_entry const& font,
    std::string const& file,
    FT_Library freetype)
{
    FT_Face face = nullptr;
    if (FT_New_Memory_Face(
            freetype,
            reinterpret_cast<FT_Byte const*>(file.data()),
            FT_Long(file.size()),
            0,
            &face))
    {
        fail("FreeType cannot load the font");
    }
    handle<FT_FaceRec_, FT_Done_Face> const face_owner(face);

    // (This uses `face`, but it doesn't take ownership of it.)
    handle<msdfgen::FontHandle, msdfgen::destroyFont> const msdfgen_font(
        msdfgen::adoptFreetypeFont(face));
    if (!msdfgen_font)
        fail("msdfgen cannot load the font");

    msdf_atlas::Charset charset;
    for (uint32_t c : font.codepoints)
        charset.add(c);
    msdf_atlas::FontGeometry geometry(&atlas.glyphs);
    if (geometry.loadCharset(msdfgen_font.get(), 1.0, charset, true, false)
        <= 0)
    {
        fail("no glyphs were found in ", font.path.string());
    }

    atlas.cap_heights.push_back(
        get_cap_height(face) * geometry.getGeometryScale());
    atlas.kerning.push_back(
        font.icons.empty() ? measure_kerning(font, file) : kerning_table());
    atlas.fonts.push_back(std::move(geometry));
}

// Choose frequencies for the symbols of one context, which add up to
// `atlas_format::frequency_total`. `counts` has the number of times that each
// symbol is used, and every symbol that's used gets a nonzero frequency.
std::vector<uint32_t>
choose_frequencies(uint32_t const* counts)
{
    constexpr uint32_t target = atlas_format::frequency_total;
    std::vector<uint32_t> frequencies(atlas_format::symbol_count);

    uint64_t const count = std::accumulate(
        counts, counts + atlas_format::symbol_count, uint64_t(0));
    if (count == 0)
    {
        frequencies[0] = target;
        return frequencies;
    }

    uint32_t total = 0;
    for (int i = 0; i != atlas_format::symbol_count; ++i)
    {
        if (counts[i] != 0)
        {
            frequencies[i]
                = std::max(uint32_t(counts[i] * uint64_t(target) / count), 1u);
            total += frequencies[i];
        }
    }
    // Correct for rounding with the largest frequencies, where it matters the
    // least.
    while (total != target)
    {
        uint32_t& largest
            = *std::max_element(frequencies.begin(), frequencies.end());
        if (total < target)
        {
            largest += target - total;
            total = target;
        }
        else
        {
            --largest;
            --total;
        }
    }
    return frequencies;
}

// Compress the atlas image `pixels`, which is tightly packed RGB. (See
// `atlas_format.hpp` for the format.)
std::vector<uint8_t>
compress_atlas_image(std::vector<uint8_t> pixels, size_t width, size_t height)
{
    using namespace atlas_format;

    struct coded_symbol
    {
        int context;
        int symbol;
    };
    std::vector<coded_symbol> symbols;
    std::vector<uint32_t> counts(size_t(context_count) * symbol_count);
    code_atlas_image(
        pixels.data(), width, height, [&](int context, auto&& get_symbol) {
            int const symbol = get_symbol();
            symbols.push_back({context, symbol});
            ++counts[size_t(context) * symbol_count + symbol];
            return symbol;
        });

    std::vector<uint8_t> compressed;
    // frequencies of the symbols in each context
    std::vector<std::vector<uint32_t>> frequencies;
    // sum of the frequencies before each symbol
    std::vector<std::vector<uint32_t>> starts;
    for (int context = 0; context != context_count; ++context)
    {
        std::vector<uint32_t> const f = choose_frequencies(
            counts.data() + size_t(context) * symbol_count);
        for (int i = 0; i != symbol_count; ++i)
        {
            if (f[i] == 0)
            {
                int additional = 0;
                while (additional != 255 && i + 1 != symbol_count
                       && f[i + 1] == 0)
                {
                    ++additional;
                    ++i;
                }
                compressed.push_back(0);
                compressed.push_back(uint8_t(additional));
            }
            else if (f[i] < 128)
            {
                compressed.push_back(uint8_t(f[i]));
            }
            else
            {
                compressed.push_back(uint8_t(128 | f[i] >> 8));
                compressed.push_back(uint8_t(f[i]));
            }
        }

        std::vector<uint32_t> s(symbol_count);
        for (int i = 1; i != symbol_count; ++i)
            s[i] = s[i - 1] + f[i - 1];
        frequencies.push_back(f);
        starts.push_back(std::move(s));
    }

    // rANS works like a stack, so encode everything in reverse.
    std::vector<uint8_t> stream;
    std::array<uint32_t, stream_state_count> states;
    states.fill(minimum_state);
    for (size_t i = symbols.size(); i-- != 0;)
    {
        auto const [context, symbol] = symbols[i];
        uint32_t const frequency = frequencies[context][symbol];
        uint32_t& state = states[i % stream_state_count];
        // Shift bytes out until there's room in the state for the symbol.
        uint32_t const limit
            = ((minimum_state >> frequency_bits) << 8) * frequency;
        while (state >= limit)
        {
            stream.push_back(uint8_t(state));
            state >>= 8;
        }
        state = ((state / frequency) << frequency_bits) + state % frequency
              + starts[context][symbol];
    }
    for (size_t i = states.size(); i-- != 0;)
    {
        for (int shift = 0; shift != 32; shift += 8)
            stream.push_back(uint8_t(states[i] >> shift));
    }
    compressed.insert(compressed.end(), stream.rbegin(), stream.rend());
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
    // The number of pixels in an em determines how accurate large text is. The
    // range is how much of the distance field the atlas covers (in pixels),
    // and it determines how small text can get. It should be at least one
    // pixel on the screen, which this is for text that's 8 pixels or larger.
    packer.setScale(40.0);
    packer.setPixelRange(msdfgen::Range(5.0));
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
    // Some glyphs are made of shapes that overlap (e.g., the hook on "c" with
    // a cedilla).
    attributes.config.overlapSupport = true;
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

    std::vector<uint8_t> pixels;
    size_t const value_count = size_t(image.width) * size_t(image.height) * 3;
    for (size_t i = 0; i != value_count; ++i)
    {
        float const value = std::clamp(image.pixels[i], 0.f, 1.f);
        pixels.push_back(uint8_t(value * 255.f + 0.5f));
    }

    size_t const width = size_t(atlas.width);
    size_t const height = size_t(atlas.height);
    atlas.image = compress_atlas_image(pixels, width, height);

    // Make sure that programs will get the same image back.
    std::vector<uint8_t> decompressed(pixels.size());
    std::vector<atlas_format::decoder_table_entry> tables(
        atlas_format::decoder_table_entry_count);
    atlas_format::decompress_atlas_image(
        atlas.image.data(),
        atlas.image.size(),
        decompressed.data(),
        width,
        height,
        tables.data());
    if (decompressed != pixels)
        fail("the compressed atlas is incorrect (this is a bug)");
}

// Generate the atlas for `set`. `files` has the contents of each font's file.
void
generate_atlas(
    font_atlas& atlas,
    font_set const& set,
    std::vector<std::string> const& files)
{
    FT_Library freetype = nullptr;
    if (FT_Init_FreeType(&freetype))
        fail("cannot initialize FreeType");
    handle<FT_LibraryRec_, FT_Done_FreeType> const freetype_owner(freetype);

    for (size_t i = 0; i != set.fonts.size(); ++i)
    {
        try
        {
            load_font_geometry(atlas, set.fonts[i], files[i], freetype);
        }
        catch (std::exception const& e)
        {
            fail("font '", set.fonts[i].id, "': ", e.what());
        }
    }
    generate_atlas_image(atlas);
}

// OUTPUT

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
    msdf_atlas::FontGeometry const& font,
    kerning_table const& kerning)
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
        size_t row = 0;
        size_t column = 0;
        if (!kerning.values.empty())
        {
            row = kerning.rows.at(glyph.getCodepoint());
            column = kerning.columns.at(glyph.getCodepoint());
        }
        out << ", " << row << ", " << column << " },\n";
    }
    out << "};\n\n";
}

// Write the kerning of a font as an array called `<id>_kerning`. (If the font
// has none, there's no array.)
void
write_kerning(
    std::ostream& out, std::string const& id, kerning_table const& kerning)
{
    if (kerning.values.empty())
        return;
    out << "int16_t const " << id << "_kerning[] = {";
    for (size_t i = 0; i != kerning.values.size(); ++i)
    {
        if (i % kerning.column_count == 0)
            out << "\n    ";
        out << kerning.values[i] << ",";
    }
    out << "\n};\n\n";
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

    for (size_t i = 0; i != set.fonts.size(); ++i)
    {
        write_glyphs(out, set.fonts[i].id, atlas.fonts[i], atlas.kerning[i]);
        write_kerning(out, set.fonts[i].id, atlas.kerning[i]);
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
        kerning_table const& kerning = atlas.kerning[i];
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
            << (kerning.values.empty() ? "nullptr" : id + "_kerning") << ", "
            << kerning.column_count << ", 1.f / " << kerning.units_per_em
            << ".f },\n";
    }
    out << "};\n\n";

    write_byte_array(out, "image", atlas.image);

    out << "} // namespace\n\nextern \"C\" alia_font_atlas const " << name
        << "_atlas;\nalia_font_atlas const " << name
        << "_atlas = {\n    fonts,\n    " << atlas.width << ",\n    "
        << atlas.height << ",\n    image,\n    sizeof(image),\n};\n";
    return out.str();
}

// Generate all of the files for `set`, which is called `name`.
void
write_font_set(
    fs::path const& out_dir, font_set const& set, std::string const& name)
{
    std::vector<std::string> files;
    for (font_entry const& font : set.fonts)
    {
        try
        {
            files.push_back(generate_font_file(font));
        }
        catch (std::exception const& e)
        {
            fail("font '", font.id, "': ", e.what());
        }
    }
    font_atlas atlas;
    generate_atlas(atlas, set, files);

    fs::path const file_dir = out_dir / "files";
    fs::path const license_dir = out_dir / "licenses";
    fs::create_directories(file_dir);
    fs::create_directories(license_dir);

    for (size_t i = 0; i != set.fonts.size(); ++i)
    {
        font_entry const& font = set.fonts[i];
        write_file(file_dir / (font.id + ".ttf"), files[i]);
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
        atlas.image.size());
}

// THE COMMAND LINE

struct command_line
{
    std::vector<fs::path> manifests;
    std::string name;
    fs::path out_dir;
    manifest_options options{
        fs::temp_directory_path() / "alia_font_cache", "latin"};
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
            command.options.cache_dir = value;
        else if (argument == "--characters")
            command.options.characters = value;
        else
            fail("unknown option: ", argument);
    }
    if (command.manifests.empty() || command.name.empty()
        || command.out_dir.empty())
    {
        fail(
            "usage: alia_asset_builder <manifest.yaml>... --name <name> "
            "--out-dir <dir> [--cache-dir <dir>] [--characters <set>]");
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
            load_manifest(set, manifest, command.options);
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
