// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Bozos (boubou666 and Arzaroth). MIT licence (see LICENSE at the repository root).
//
// PS2 memory card images (an 8 MB card with its ECC, .ps2 as PCSX2 keeps its cards) and a port's card folders
// (libmc's host folder, McCard: <dir>/mc0, a save per folder): saves read from one, written to the other, both ways.
// Written from the card's published layout (superblock, two-level FAT, 512-byte directory entries, 16 spare bytes of
// ECC a page), no emulator's or other tool's code. Spec: docs/specs/libraries.md section 7.1. tools/memcard/
// ps2_memcard.py is the same in Python (the test bench's): both build the same bytes from the same saves.
#pragma once

#include "bozo/libs/mc.h"

#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

namespace bozo::libs::mcimage
{
    constexpr size_t kPage = 512, kSpare = 16, kRawPage = kPage + kSpare;
    constexpr uint32_t kClusters = 8192, kPagesPerCluster = 2, kCluster = kPage * kPagesPerCluster;
    constexpr size_t kCardBytes = size_t(kClusters) * kPagesPerCluster * kRawPage; // 8,650,752

    struct CardError : std::runtime_error
    {
        using std::runtime_error::runtime_error;
    };

    // A save (a folder in the card's root), a file of it, or a folder inside it. Dates are the card's: the console's
    // clock, Japan time.
    struct Entry
    {
        std::string name;
        bool directory = false;
        uint16_t mode = 0;      // 0: the usual one (a folder's 0x8427, a file's 0x8417)
        uint32_t attributes = 0;
        McDate created, modified;
        std::vector<uint8_t> data;     // a file's bytes
        std::vector<Entry> children;   // a folder's entries, in their order
        uint64_t size() const;         // a folder: its files' bytes
    };

    // The 3 ECC bytes of 128 data bytes, and a page's 16 spare bytes (4 of those, then 4 zero).
    void chunkEcc(const uint8_t *chunk, uint8_t out[3]);
    void pageSpare(const uint8_t *page, uint8_t out[kSpare]);

    // The card's saves (the root's entries, in their order). badPages: the pages whose ECC is wrong (page 1, the
    // superblock cluster's second page, left out: PCSX2's own cards keep bytes there under an empty page's ECC).
    std::vector<Entry> readCard(const std::vector<uint8_t> &image, std::vector<uint32_t> *badPages = nullptr);
    std::vector<Entry> readCardFile(const std::filesystem::path &path);
    // A newly formatted card holding these saves, with its ECC (CardError when they do not fit).
    std::vector<uint8_t> buildCard(const std::vector<Entry> &saves);

    // A port's card folder (mc0): its saves, files in the order McCard lists them (creation time where the host keeps
    // one, else write time, then the name), dates from their write times. Missing folder: none.
    std::vector<Entry> readFolder(const std::filesystem::path &folder);
    // A save written as <folder>/<name>, its files' write times its dates. A name a host folder cannot take: CardError.
    void writeSave(const Entry &save, const std::filesystem::path &folder);

    // The saves named (all when `names` is empty) copied from a card into a card folder. A save already there is
    // moved to <folder>.backup-<stamp> first (stamp: "20261211-184959", the local time). Returns what it did, a line
    // each.
    std::vector<std::string> importSaves(const std::vector<Entry> &cardSaves, const std::vector<std::string> &names,
                                         const std::filesystem::path &folder, const std::string &stamp);
    // The folder's saves written to a card file: added to its own saves when it is a card already (a save of the same
    // name replaced; the file kept as <card>.bak first), a new formatted card otherwise. Written whole to <card>.tmp,
    // then renamed. Returns the saves written.
    std::vector<std::string> exportSaves(const std::filesystem::path &folder, const std::filesystem::path &card);

    // The current time on the card's clock (Japan time), and a card date as text ("2026-12-11 18:41").
    McDate nowOnCard();
    std::string dateText(const McDate &date);
    // "SCES-53312" from a boot ELF's name ("SCES_533.12"), the code a game's save folders carry ("BESCES-53312SC3");
    // empty when it has none.
    std::string productCode(const std::string &bootElf);
}
