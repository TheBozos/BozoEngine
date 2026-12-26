// bozo-translation-tests: translation files (bozo/text/translation.h) and the data a port lays over the disc
// (bozo/libs/cd.h, DiscImage::addData / replaceFile).
#include "bozo/libs/cd.h"
#include "bozo/text/translation.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace
{
    int g_failures = 0;
    void check(const char *what, bool ok)
    {
        if (ok)
            return;
        ++g_failures;
        std::printf("FAIL %s\n", what);
    }

    namespace fs = std::filesystem;

    void write(const fs::path &file, const std::string &text)
    {
        std::ofstream(file, std::ios::binary) << text;
    }

    void put32(std::vector<uint8_t> &d, size_t at, uint32_t v)
    {
        for (int i = 0; i < 4; ++i) d[at + i] = uint8_t(v >> (8 * i));
    }

    // A directory record of an ISO 9660 image.
    size_t record(std::vector<uint8_t> &d, size_t at, uint32_t sector, uint32_t bytes, const std::string &name, bool dir)
    {
        const size_t length = (33 + name.size() + 1) & ~size_t(1);
        d[at] = uint8_t(length);
        put32(d, at + 2, sector);
        put32(d, at + 10, bytes);
        d[at + 25] = dir ? 2 : 0;
        d[at + 32] = uint8_t(name.size());
        std::memcpy(&d[at + 33], name.data(), name.size());
        return at + length;
    }

    // A 21-sector image: the volume descriptor at 16, its root directory at 18 (FILE.BIN;1 at 19, 5 bytes; DIR at 20).
    fs::path image(const fs::path &folder)
    {
        std::vector<uint8_t> d(21 * 2048, 0);
        uint8_t *pvd = &d[16 * 2048];
        pvd[0] = 1;
        std::memcpy(pvd + 1, "CD001", 5);
        record(d, 16 * 2048 + 156, 18, 2048, std::string(1, '\0'), true);
        size_t at = record(d, 18 * 2048, 18, 2048, std::string(1, '\0'), true);
        at = record(d, at, 18, 2048, std::string(1, '\1'), true);
        at = record(d, at, 19, 5, "FILE.BIN;1", false);
        record(d, at, 20, 2048, "DIR", true);
        std::memcpy(&d[19 * 2048], "hello", 5);
        const fs::path file = folder / "disc.iso";
        std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char *>(d.data()), std::streamsize(d.size()));
        return file;
    }

    void discOverlay(const fs::path &folder)
    {
        bozo::libs::DiscImage disc;
        check("overlay: addData before open answers 0", disc.addData({1, 2, 3}) == 0);
        std::string error;
        check("overlay: the image opens", disc.open(image(folder).string(), error));
        uint32_t lbn = 0, bytes = 0;
        check("overlay: the disc's own file", disc.findFile("cdrom0:\\FILE.BIN;1", lbn, bytes) && lbn == 19 && bytes == 5);

        std::vector<uint8_t> data(3000, 0xAB);
        const uint32_t first = disc.addData(data);
        check("overlay: data follows the image", first == 21 && disc.overlaySectors() == 2 && disc.sectors() == 21);
        std::vector<uint8_t> out(4 * 2048, 0xFF);
        check("overlay: a read across the image's end", disc.read(20, 4, out.data()));
        check("overlay: the image's sector", out[0] == 0 && out[2047] == 0);
        check("overlay: the data's sectors", out[2048] == 0xAB && out[2048 + 2999] == 0xAB && out[2048 + 3000] == 0);
        check("overlay: past the data reads zeros", out[3 * 2048] == 0 && out[4 * 2048 - 1] == 0);

        check("overlay: replaceFile", disc.replaceFile("\\file.bin", std::vector<uint8_t>{'w', 'o', 'r', 'l', 'd', '!'}));
        check("overlay: the replaced file's place", disc.findFile("cdrom0:\\FILE.BIN;1", lbn, bytes) && lbn == 23 && bytes == 6);
        check("overlay: any case, any slashes", disc.findFile("/File.bin", lbn, bytes) && lbn == 23);
        std::vector<uint8_t> sector(2048);
        check("overlay: the replaced contents", disc.read(23, 1, sector.data()) && std::memcmp(sector.data(), "world!", 6) == 0);
        check("overlay: a new file by path", disc.replaceFile("DIR/NEW.TXT", {'x'}) && disc.findFile("dir\\new.txt;1", lbn, bytes) &&
                                               lbn == 24 && bytes == 1);
        check("overlay: an empty file has a sector", disc.replaceFile("DIR/EMPTY", {}) && disc.findFile("DIR/EMPTY", lbn, bytes) &&
                                                         lbn == 25 && bytes == 0 && disc.overlaySectors() == 5);

        // Another image after them, read from its file: three sectors of 1, 2, 3 and a part of a fourth (not a sector).
        const fs::path other = folder / "other.bin";
        std::vector<uint8_t> o(3 * 2048 + 100);
        for (size_t i = 0; i < o.size(); ++i)
            o[i] = uint8_t(i / 2048 + 1);
        std::ofstream(other, std::ios::binary).write(reinterpret_cast<const char *>(o.data()), std::streamsize(o.size()));
        check("overlay: addImage", disc.addImage(other.string()) == 26 && disc.overlaySectors() == 8 && disc.sectors() == 21);
        check("overlay: addImage of no file", disc.addImage((folder / "none.bin").string()) == 0 && disc.overlaySectors() == 8);
        check("overlay: data after an image", disc.addData({9}) == 29);
        std::vector<uint8_t> all(7 * 2048, 0xFF);
        check("overlay: a read across data, image, data and the end", disc.read(24, 7, all.data()));
        check("overlay: each in its place", all[0] == 'x' && all[2048] == 0 && all[2 * 2048] == 1 && all[4 * 2048 + 2047] == 3 &&
                                                all[5 * 2048] == 9 && all[6 * 2048] == 0);
        check("overlay: inside the image", disc.read(27, 1, sector.data()) && sector[0] == 2 && sector[2047] == 2);
    }

    void translationFiles(const fs::path &folder)
    {
        const fs::path a = folder / "a", b = folder / "b";
        fs::create_directories(a);
        fs::create_directories(b);
        write(a / "1_es.json", "\xEF\xBB\xBF{\"format\": \"bozo-translation-1\", \"game\": \"SCUS-97111\", \"language\": \"es\",\n"
                               " \"name\": \"Espa\xC3\xB1ol\", \"version\": 3, \"tags\": [1, true, null],\n"
                               " \"files\": {\"gedit/s01/s01\": {\"100\": \"\xC2\xBFQu\xC3\xA9?\\n{ff03}\", \"101\": \"\\u00e1\\ud83d\\ude00\"}}}");
        write(a / "2_other.json", "{\"format\": \"bozo-translation-1\", \"game\": \"SLES-00000\", \"language\": \"es\", \"files\": {}}");
        write(a / "3_bad.json", "{\"format\": \"bozo-translation-1\", \"language\": \"pt\",\n \"files\": {\"x\": {\"1\": \"open}}}");
        write(a / "notes.txt", "not a translation");
        write(b / "es_fix.json", "{\"format\": \"bozo-translation-1\", \"language\": \"es\", \"author\": \"someone\",\n"
                                 " \"files\": {\"gedit/s01/s01\": {\"101\": \"arreglado\"}, \"opdat/optext\": {\"5\": \"x\"}}}");
        write(b / "pt.json", "{\"format\": \"bozo-translation-1\", \"language\": \"pt\", \"name\": \"Portugu\xC3\xAAs\", \"base\": \"en\"}");

        std::vector<std::string> errors;
        const auto list = bozo::text::loadAll({a, folder / "missing", b}, "SCUS-97111", errors);
        check("loadAll: two languages", list.size() == 2 && list[0].language == "es" && list[1].language == "pt");
        check("loadAll: one error, with its line", errors.size() == 1 && errors[0].find("3_bad.json") != std::string::npos &&
                                                       errors[0].find("line 2") != std::string::npos);
        if (list.size() != 2)
            return;
        const auto &es = list[0];
        check("load: name in UTF-8", es.name == "Espa\xC3\xB1ol");
        check("load: escapes", es.files.at("gedit/s01/s01").at("100") == "\xC2\xBFQu\xC3\xA9?\n{ff03}");
        check("merge: a later file's message wins", es.files.at("gedit/s01/s01").at("101") == "arreglado");
        check("merge: a later file's new file", es.files.at("opdat/optext").at("5") == "x" && es.messages() == 3);
        check("merge: fields and sources", es.author == "someone" && es.sources.size() == 2);
        check("load: base", list[1].base == "en" && list[1].files.empty());

        bozo::text::Translation t;
        std::string error;
        write(folder / "nofmt.json", "{\"language\": \"es\"}");
        check("load: format required", !bozo::text::load(folder / "nofmt.json", t, error) && error.find("format") != std::string::npos);
        write(folder / "latin1.json", "{\"format\": \"bozo-translation-1\", \"language\": \"es\", \"name\": \"Espa\xF1ol\"}");
        check("load: not UTF-8", !bozo::text::load(folder / "latin1.json", t, error) && error.find("UTF-8") != std::string::npos);
        write(folder / "trail.json", "{\"format\": \"bozo-translation-1\", \"language\": \"es\"} x");
        check("load: text after the object", !bozo::text::load(folder / "trail.json", t, error));

        std::u32string u;
        check("utf8: round trip", bozo::text::decodeUtf8("a\xC3\xB1\xE2\x82\xAC\xF0\x9F\x98\x80", u) && u.size() == 4 &&
                                      bozo::text::encodeUtf8(u) == "a\xC3\xB1\xE2\x82\xAC\xF0\x9F\x98\x80");
        check("utf8: overlong refused", !bozo::text::decodeUtf8("\xC0\xAF", u));
    }
} // namespace

int main()
{
    const fs::path folder = fs::temp_directory_path() / "bozo-translation-tests";
    std::error_code ec;
    fs::remove_all(folder, ec);
    fs::create_directories(folder);
    discOverlay(folder);
    translationFiles(folder);
    fs::remove_all(folder, ec);
    std::printf(g_failures ? "%d failure(s)\n" : "translation tests: all passed\n", g_failures);
    return g_failures ? 1 : 0;
}
