// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Bozos (boubou666 and Arzaroth). MIT licence (see LICENSE at the repository root).
//
// PS2 memory card images (bozo/libs/mc_image.h): cards built from sample saves read back with every page's ECC right,
// saves through a card folder and back, an import replacing a save (the old one kept), an export added to a card's
// own saves (the card kept as .bak), a card too full refused. A card file given as the first argument is read whole
// and built again from its saves (its ECC checked, the superblock and FAT the same).
#include "bozo/libs/mc_image.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>

using namespace bozo::libs;
using namespace bozo::libs::mcimage;
namespace fs = std::filesystem;

namespace
{
    int g_failures = 0;
    void check(bool ok, const char *what)
    {
        if (!ok)
        {
            std::printf("FAILED: %s\n", what);
            ++g_failures;
        }
    }

    bool same(std::vector<Entry> a, std::vector<Entry> b)
    {
        if (a.size() != b.size())
            return false;
        const auto byName = [](const Entry &x, const Entry &y) { return x.name < y.name; };
        std::sort(a.begin(), a.end(), byName);
        std::sort(b.begin(), b.end(), byName);
        for (size_t i = 0; i < a.size(); ++i)
        {
            if (a[i].name != b[i].name || a[i].directory != b[i].directory)
                return false;
            if (a[i].directory ? !same(a[i].children, b[i].children) : a[i].data != b[i].data)
                return false;
        }
        return true;
    }

    Entry file(const char *name, std::vector<uint8_t> data, const McDate &when)
    {
        Entry e;
        e.name = name;
        e.data = std::move(data);
        e.created = e.modified = when;
        return e;
    }

    Entry folder(const char *name, std::vector<Entry> children, const McDate &when)
    {
        Entry e;
        e.name = name;
        e.directory = true;
        e.children = std::move(children);
        e.created = e.modified = when;
        return e;
    }

    std::vector<uint8_t> bytes(size_t n, uint32_t seed)
    {
        std::mt19937 random(seed);
        std::vector<uint8_t> out(n);
        for (uint8_t &b : out)
            b = uint8_t(random());
        return out;
    }

    void realCard(const char *path)
    {
        std::ifstream in(path, std::ios::binary);
        const std::vector<uint8_t> raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::vector<uint32_t> bad;
        const std::vector<Entry> saves = readCard(raw, &bad);
        std::printf("%s: %zu save(s), %zu page(s) with a wrong ECC\n", path, saves.size(), bad.size());
        check(bad.empty(), "a real card's ECC");
        const std::vector<uint8_t> built = buildCard(saves);
        check(std::memcmp(built.data(), raw.data(), 0x152) == 0, "a real card's superblock built again"); // (bytes past its fields: whatever formatted it)
        // The indirect FAT cluster as a card's formatting writes it.
        const size_t ifc = 8 * 2 * kRawPage;
        check(std::memcmp(built.data() + ifc, raw.data() + ifc, 2 * kRawPage) == 0, "a real card's indirect FAT built again");
        check(same(readCard(built), saves), "a real card's saves built again");
    }
}

int main(int argc, char **argv)
{
    // The ECC: an empty chunk's, and one with a single odd byte at index 5.
    {
        uint8_t chunk[128] = {}, out[3];
        chunkEcc(chunk, out);
        check(out[0] == 0x77 && out[1] == 0x7F && out[2] == 0x7F, "an empty chunk's ECC");
        chunk[5] = 0x01;
        chunkEcc(chunk, out);
        check(out[0] == 0x70 && out[1] == 0x05 && out[2] == 0x7A, "a one-byte chunk's ECC");
    }

    McDate when;
    when.year = 2026;
    when.month = 12;
    when.day = 6;
    when.hour = 3;
    when.minute = 0;
    when.second = 8;
    std::vector<uint8_t> icon(1024);
    for (size_t i = 0; i < icon.size(); ++i)
        icon[i] = uint8_t(i);
    const std::vector<Entry> sample = {
        folder("BESAMPLE-00001",
               {file("icon.sys", icon, when), file("normal.ico", bytes(26802, 1), when), file("BESAMPLE-00001", bytes(273408, 2), when)},
               when),
        folder("BESAMPLE-00002", {file("empty", {}, when), folder("sub", {file("deep", std::vector<uint8_t>(3000, 'x'), when)}, when)},
               when),
    };

    const std::vector<uint8_t> image = buildCard(sample);
    check(image.size() == kCardBytes, "a card's size");
    std::vector<uint32_t> bad;
    const std::vector<Entry> read = readCard(image, &bad);
    check(bad.empty(), "a built card's ECC");
    check(same(read, sample), "a built card read back");
    check(!read.empty() && read[0].name == "BESAMPLE-00001" && read[0].children.size() == 3 && read[0].children[0].name == "icon.sys",
          "the card's order");
    check(!read.empty() && dateText(read[0].modified) == "2026-12-06 03:00", "a save's date");
    check(buildCard(read) == image, "the same saves, the same card");

    const fs::path tmp = fs::temp_directory_path() / "bozo-mc-image-tests";
    std::error_code ec;
    fs::remove_all(tmp, ec);
    fs::create_directories(tmp / "port", ec);
    {
        // A card's saves into a port's card folder and back.
        const fs::path mc0 = tmp / "port" / "mc0";
        importSaves(read, {}, mc0, "20261211-000000");
        const std::vector<Entry> again = readFolder(mc0);
        check(same(again, sample), "card to folder and back");
        check(!again.empty() && dateText(again[0].modified) == "2026-12-06 03:00", "a save's date through a folder");
        check(buildCard(again) == buildCard(readFolder(mc0)), "the same folder, the same card");

        // An import of a save already there: the old one moved aside.
        std::vector<Entry> changed = {read[0]};
        changed[0].children[1].data = bytes(26802, 3);
        const std::vector<std::string> lines = importSaves(changed, {"BESAMPLE-00001"}, mc0, "20261211-000001");
        check(lines.size() == 2, "an import's lines");
        const fs::path backup = tmp / "port" / "mc0.backup-20261211-000001" / "BESAMPLE-00001" / "normal.ico";
        check(fs::file_size(backup, ec) == 26802 && !fs::exists(tmp / "port" / "mc0.importing"), "the replaced save kept");
        check(same(readFolder(mc0), {changed[0], read[1]}), "the imported save in place");

        // An export to a new card, then added to a card holding another game's save.
        const fs::path card = tmp / "card.ps2";
        exportSaves(mc0, card);
        check(same(readCardFile(card), {changed[0], read[1]}), "an export to a new card");
        Entry other = folder("BASLUS-99999", {file("data", bytes(5000, 4), when)}, when);
        {
            const std::vector<uint8_t> otherCard = buildCard({other, read[1]});
            std::ofstream(card, std::ios::binary).write(reinterpret_cast<const char *>(otherCard.data()), otherCard.size());
        }
        exportSaves(mc0, card);
        check(same(readCardFile(card), {other, changed[0], read[1]}), "an export added to a card's own saves");
        check(same(readCardFile(card.string() + ".bak"), {other, read[1]}), "the card kept as .bak");

        // A file that is not a card is not overwritten.
        const fs::path text = tmp / "notes.ps2";
        std::ofstream(text) << "not a card";
        bool refused = false;
        try
        {
            exportSaves(mc0, text);
        }
        catch (const CardError &)
        {
            refused = true;
        }
        check(refused && fs::file_size(text, ec) == 10, "a file that is not a card kept");
    }
    fs::remove_all(tmp, ec);

    {
        bool refused = false;
        try
        {
            buildCard({folder("BIG", {file("f", std::vector<uint8_t>(size_t(kCluster) * 8135), when)}, when)});
        }
        catch (const CardError &)
        {
            refused = true;
        }
        check(refused, "saves too large for a card refused");
    }
    check(productCode("SCES_533.12") == "SCES-53312" && productCode("SLUS_212.16") == "SLUS-21216" && productCode("main.elf").empty(),
          "a boot ELF's product code");

    if (argc > 1)
        realCard(argv[1]);

    std::printf(g_failures ? "%d failure(s)\n" : "mc_image: all passed\n", g_failures);
    return g_failures ? 1 : 0;
}
