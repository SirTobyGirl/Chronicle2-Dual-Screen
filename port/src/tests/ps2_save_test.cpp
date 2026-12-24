#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "platform/paths.hpp"
#include "platform_fixture.hpp"
#include "ps2_save.hpp"
#include "save_json.hpp"
#include "save_slots.hpp"
#include "userdata.hpp"

namespace fs = std::filesystem;

namespace {
using Bytes = std::vector<std::byte>;

constexpr std::size_t kHeader = offsetof(SAVEDATA_FORMAT, save_data);
constexpr std::size_t kPhotosAt = 0x80 + 0x1D2A0 + 0x7F30 + 0x408; // of the PS2 file: save data, user data, invent data, photo

template <typename T>
void Put(Bytes &bytes, std::size_t at, T value) {
    std::memcpy(bytes.data() + at, &value, sizeof(value));
}

void Add(Bytes &bytes, const Bytes &more) { bytes.insert(bytes.end(), more.begin(), more.end()); }

int Digit(const Bytes &save, std::size_t size) {
    int sum = 0;
    for (std::size_t at = 0; at + 64 <= size; at += 64) {
        sum += static_cast<int>(save[kHeader + at]) % 255;
    }
    return sum;
}

void Sign(Bytes &save) {
    constexpr std::size_t kData = 0x65930;
    Put(save, offsetof(SAVEDATA_FORMAT, check_digit), Digit(save, kData));
    Put(save, offsetof(SAVEDATA_FORMAT, check_digit_half), Digit(save, kData / 2));
}

// The port's image as the PS2 writes it: the photos' pointers have 4 bytes, and hold an address of the console's.
Bytes OnPs2(const SAVEDATA_FORMAT &image, std::uint32_t pointer = 0x01234560) {
    Bytes       save(kPs2SaveBytes);
    const auto *from = reinterpret_cast<const std::byte *>(&image);
    std::memcpy(save.data(), from, kPhotosAt);
    for (std::size_t i = 0; i < 30; ++i) {
        std::memcpy(save.data() + kPhotosAt + (i * 0x18), from + kPhotosAt + (i * sizeof(USER_PICTURE_INFO)), 0x14);
        Put(save, kPhotosAt + (i * 0x18) + 0x14, pointer);
    }
    const std::size_t rest = kPhotosAt + (std::size_t{30} * 0x18);
    std::memcpy(save.data() + rest, from + kPhotosAt + (30 * sizeof(USER_PICTURE_INFO)), kPs2SaveBytes - rest);
    Sign(save);
    return save;
}

// A town as the PS2 keeps it, inside the save: the reverse of TownLayoutFromRecord.
void Record(const TownLayout &town, CEditData &data) {
    ASSERT_LE(town.parts.size(), std::size(data.parts));
    for (std::size_t i = 0; i < town.parts.size(); ++i) {
        const TownPart &part = town.parts[i];
        data.parts[i].id = part.id;
        data.parts[i].state = part.state;
        data.parts[i].angle = part.angle;
        data.parts[i].house_no = part.house_no;
        std::ranges::copy(part.pos, data.parts[i].pos);
        for (std::size_t c = 0; c < part.color.size(); ++c) {
            std::ranges::copy(part.color[c], data.parts[i].color[c]);
        }
    }
    ASSERT_LE(town.houses.size(), std::size(data.house));
    for (std::size_t i = 0; i < town.houses.size(); ++i) {
        data.house[i].npc_no = town.houses[i].npc_no;
    }
    ASSERT_LE(town.place_log.size(), std::size(data.place_log));
    std::ranges::copy(town.place_log, data.place_log);
    std::size_t at = 0;
    for (const TownGrid &grid : town.grids) {
        EditDataGrid header{};
        header.num_x = static_cast<decltype(header.num_x)>(grid.num_x);
        header.num_z = static_cast<decltype(header.num_z)>(grid.num_z);
        std::ranges::copy(grid.pos, header.pos);
        ASSERT_LE(at + sizeof(header) + grid.cells.size(), sizeof(data.grid));
        std::memcpy(&data.grid[at], &header, sizeof(header));
        std::ranges::copy(grid.cells, &data.grid[at + sizeof(header)]);
        at += sizeof(header) + grid.cells.size() + (grid.cells.size() & 1);
    }
}

Bytes Entry(std::uint16_t mode, std::size_t length, std::uint32_t cluster, std::string_view name) {
    Bytes entry(512);
    Put(entry, 0, mode);
    Put(entry, 4, static_cast<std::uint32_t>(length));
    Put(entry, 0x10, cluster);
    std::memcpy(entry.data() + 0x40, name.data(), name.size());
    return entry;
}

constexpr std::uint16_t kDirectory = 0x8427, kFile = 0x8497;
constexpr const char   *kName = "BESCES-51190dkcl0";

Bytes Psu(const Bytes &save, const char *name = kName) {
    Bytes file = Entry(kDirectory, 4, 0, name);
    Add(file, Entry(kDirectory, 0, 0, "."));
    Add(file, Entry(kDirectory, 0, 0, ".."));
    Add(file, Entry(kFile, 964, 0, "icon.sys"));
    file.resize(file.size() + 1024);
    Add(file, Entry(kFile, save.size(), 0, name));
    Add(file, save);
    file.resize((file.size() + 1023) / 1024 * 1024);
    return file;
}

// A small card: clusters 0 to 7 the superblock, 8 the table of tables, 9 to 14 the table, and files from 16 on. The save's
// clusters lie in reverse, so that nothing is found without the table.
Bytes Card(const Bytes &save, bool check_bytes) {
    constexpr std::uint32_t kClusters = 1024, kFirst = 16, kLast = 0xFFFFFFFF;
    Bytes                   card(std::size_t{kClusters} * 1024);
    std::memcpy(card.data(), "Sony PS2 Memory Card Format 1.2.0.0", 35);
    Put(card, 0x28, std::uint16_t{512});
    Put(card, 0x2A, std::uint16_t{2});
    Put(card, 0x2C, std::uint16_t{16});
    Put(card, 0x30, kClusters);
    Put(card, 0x34, kFirst);
    Put(card, 0x3C, std::uint32_t{0});
    Put(card, 0x50, std::uint32_t{8});
    for (std::uint32_t i = 0; i < 4; ++i) {
        Put(card, (8 * 1024) + (i * 4), 9 + i);
    }
    const auto Link = [&](std::uint32_t cluster, std::uint32_t next) { Put(card, (9 * 1024) + (cluster * 4), next == kLast ? next : next | 0x80000000U); };
    const auto Write = [&](std::uint32_t cluster, const Bytes &bytes) { std::ranges::copy(bytes, card.begin() + static_cast<std::ptrdiff_t>((kFirst + cluster) * 1024)); };
    Bytes      root = Entry(kDirectory, 3, 0, ".");
    Add(root, Entry(kDirectory, 0, 0, ".."));
    Write(0, root);
    Link(0, 5);
    Write(5, Entry(kDirectory, 3, 1, kName));
    Link(5, kLast);
    const auto    count = static_cast<std::uint32_t>((save.size() + 1023) / 1024);
    std::uint32_t at = 10 + count - 1;
    Bytes         directory = Entry(kDirectory, 0, 0, ".");
    Add(directory, Entry(kDirectory, 0, 0, ".."));
    Write(1, directory);
    Link(1, 7);
    Write(7, Entry(kFile, save.size(), at, kName));
    Link(7, kLast);
    for (std::uint32_t i = 0; i < count; ++i, --at) {
        const auto from = save.begin() + static_cast<std::ptrdiff_t>(i) * 1024;
        Write(at, {from, i + 1 == count ? save.end() : from + 1024});
        Link(at, i + 1 == count ? kLast : at - 1);
    }
    if (!check_bytes) {
        return card;
    }
    Bytes raw;
    for (std::size_t page = 0; page < card.size(); page += 512) {
        raw.insert(raw.end(), card.begin() + static_cast<std::ptrdiff_t>(page), card.begin() + static_cast<std::ptrdiff_t>(page + 512));
        raw.insert(raw.end(), 16, std::byte{0xAA});
    }
    return raw;
}

class Ps2SaveTest : public testing::Test {
protected:
    fs::path                         root;
    std::unique_ptr<SAVEDATA_FORMAT> image = std::make_unique<SAVEDATA_FORMAT>();

    void SetUp() override {
        root = fs::temp_directory_path() / ("dc2_ps2_save_" + std::to_string(dc::test::ProcessId())) / "save";
        fs::remove_all(root.parent_path());
        fs::create_directories(root / "saves");
        PathsSetSaveRoot(root);
        std::strcpy(image->version, "dc2Ver4");
        image->map_no = 10;
        image->unique_counter = 7;
        image->save_data.map_no = 10;
        image->save_data.game_progress = 2;
        image->save_data.play_time = 60000;
        CUserDataManager &user = *image->save_data.GetUserDataManager();
        user.money = 4321;
        user.last_refresh_time = 6000;
        user.aquarium.last_time = 4800;
        user.invent_data.shutter_num = 12;
        for (short i = 0; i < 30; ++i) {
            user.invent_data.photo[i].used = 1;
            user.invent_data.photo[i].map_no = i;
            user.invent_data.photo[i].neta_id = static_cast<short>(1000 + i);
            user.invent_data.photo_work[i][5] = static_cast<u_short>(i * 7);
        }
        user.invent_data.created_item[0].item_id = 99;
        CEditData &town = image->save_data.edit_data[1];
        town.Initialize();
        town.culture_point = 42;
        town.parts[3].id = 17;
        town.parts[3].house_no = 2;
        town.house[1].npc_no = 8;
        image->save_data.bit_ctrl = 3; // near the end, past all that moves
    }

    void TearDown() override {
        PathsReset();
        std::error_code error;
        fs::remove_all(root.parent_path(), error);
    }

    void ExpectSame(int number) const {
        auto document = std::make_unique<SaveDocument>();
        ASSERT_EQ(SaveSlotRead(SaveSlotPath(number), *document), SaveSlotState::Ready);
        CUserDataManager &user = *document->image.save_data.GetUserDataManager();
        EXPECT_EQ(user.money, 4321);
        EXPECT_EQ(user.invent_data.shutter_num, 12);
        EXPECT_EQ(user.invent_data.photo[29].map_no, 29);
        EXPECT_EQ(user.invent_data.photo[29].neta_id, 1029);
        EXPECT_EQ(user.invent_data.photo[29].image, nullptr);
        EXPECT_EQ(user.invent_data.photo_work[29][5], 203);
        EXPECT_EQ(user.invent_data.created_item[0].item_id, 99);
        EXPECT_EQ(document->image.save_data.edit_data[1].culture_point, 42);
        ASSERT_EQ(document->towns[1].parts.size(), 4);
        EXPECT_EQ(document->towns[1].parts[3].id, 17);
        EXPECT_EQ(document->towns[1].parts[3].house_no, 2);
        EXPECT_EQ(document->towns[1].houses[1].npc_no, 8);
        EXPECT_EQ(document->image.save_data.bit_ctrl, 3);
        EXPECT_EQ(document->image.unique_counter, 7);
    }
};

TEST_F(Ps2SaveTest, EveryKindOfFileGivesTheSameSave) {
    const Bytes save = OnPs2(*image);
    for (const Bytes &file : {save, Psu(save), Card(save, false), Card(save, true)}) {
        const auto found = Ps2SavesIn(file);
        ASSERT_EQ(found.size(), 1);
        EXPECT_TRUE(found[0].bytes == save);
    }
    EXPECT_EQ(Ps2SavesIn(Card(save, true))[0].name, kName);
}

TEST_F(Ps2SaveTest, ComesInOnceUnderAFreeNumber) {
    const Bytes file = Psu(OnPs2(*image));
    std::ofstream(root / "saves/BESCES-51190dkcl0.json") << "taken";
    const Ps2Import first = SaveSlotImportPs2(file);
    EXPECT_EQ(first.found, 1);
    EXPECT_EQ(first.imported, 1);
    EXPECT_EQ(first.number, 1);
    ExpectSame(1);
    const Ps2Import second = SaveSlotImportPs2(file);
    EXPECT_EQ(second.imported, 0);
    EXPECT_EQ(second.already, 1);
    EXPECT_FALSE(fs::exists(SaveSlotPath(2)));
}

TEST_F(Ps2SaveTest, TheUsGamesClockIsConverted) {
    ASSERT_EQ(SaveSlotImportPs2(Psu(OnPs2(*image), "BASCUS-97213dkcl0")).imported, 1);
    auto document = std::make_unique<SaveDocument>();
    ASSERT_EQ(SaveSlotRead(SaveSlotPath(0), *document), SaveSlotState::Ready);
    EXPECT_EQ(document->image.save_data.play_time, 50000);
    EXPECT_EQ(document->image.save_data.GetUserDataManager()->last_refresh_time, 5000);
    EXPECT_EQ(document->image.save_data.GetUserDataManager()->aquarium.last_time, 4000);
}

TEST_F(Ps2SaveTest, DamagedSavesAreRefused) {
    Bytes save = OnPs2(*image);
    save[kHeader + 0x40000] ^= std::byte{1};
    const Ps2Import changed = SaveSlotImportPs2(save);
    EXPECT_EQ(changed.damaged, 1);
    EXPECT_EQ(changed.imported, 0);
    image->incomplete = 1;
    EXPECT_EQ(SaveSlotImportPs2(OnPs2(*image)).damaged, 1);
    EXPECT_TRUE(fs::is_empty(root / "saves"));
}

TEST_F(Ps2SaveTest, OtherAndCutOffFilesHoldNothing) {
    const Bytes save = OnPs2(*image);
    EXPECT_TRUE(Ps2SavesIn({}).empty());
    EXPECT_TRUE(Ps2SavesIn(Bytes(5000, std::byte{0xFF})).empty());
    for (const Bytes &whole : {save, Psu(save), Card(save, false), Card(save, true)}) {
        for (const std::size_t part : {1, 100, 512, 1600, 9000, 200000}) {
            EXPECT_TRUE(Ps2SavesIn(Bytes(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(part))).empty());
        }
    }
    Bytes max(4096);
    std::memcpy(max.data(), "Ps2PowerSave", 12);
    Put(max, 0x54, std::uint32_t{3});
    Put(max, 0x58, std::uint32_t{9000000});
    EXPECT_TRUE(Ps2SavesIn(max).empty());
    // A table that leads back to where it was must end.
    Bytes card = Card(save, false);
    Put(card, 9 * 1024, std::uint32_t{0x80000000});
    EXPECT_TRUE(Ps2SavesIn(card).empty());
}

// Aid for checking against other programs' files: DC_PS2_JSON is a save of the port, written to DC_PS2_OUT as a PS2 has it;
// DC_PS2_IN is brought in and must come out as DC_PS2_JSON.
TEST_F(Ps2SaveTest, FilesOfOtherPrograms) {
    const char *json = std::getenv("DC_PS2_JSON");
    const char *out = std::getenv("DC_PS2_OUT");
    const char *in = std::getenv("DC_PS2_IN");
    if (json == nullptr) {
        GTEST_SKIP() << "DC_PS2_JSON names a save";
    }
    auto wanted = std::make_unique<SaveDocument>();
    ASSERT_EQ(SaveSlotRead(json, *wanted), SaveSlotState::Ready);
    if (out != nullptr) {
        auto copy = std::make_unique<SAVEDATA_FORMAT>(wanted->image);
        for (std::size_t i = 0; i < wanted->towns.size(); ++i) {
            Record(wanted->towns[i], copy->save_data.edit_data[i]);
        }
        if (std::string_view(out).contains("BASCUS")) { // the US game counts in sixtieths of a second
            copy->save_data.play_time = copy->save_data.play_time * 6 / 5;
            copy->save_data.GetUserDataManager()->last_refresh_time = copy->save_data.GetUserDataManager()->last_refresh_time * 6 / 5;
            copy->save_data.GetUserDataManager()->aquarium.last_time = copy->save_data.GetUserDataManager()->aquarium.last_time * 6 / 5;
        }
        const Bytes save = OnPs2(*copy, 0);
        std::ofstream(out, std::ios::binary).write(reinterpret_cast<const char *>(save.data()), static_cast<std::streamsize>(save.size()));
    }
    if (in != nullptr) {
        std::ifstream     file(in, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(file)), {});
        ASSERT_EQ(SaveSlotImportPs2(std::as_bytes(std::span(text))).imported, 1);
        auto got = std::make_unique<SaveDocument>();
        ASSERT_EQ(SaveSlotRead(SaveSlotPath(0), *got), SaveSlotState::Ready);
        wanted->spawn.reset();
        // A PS2 record always has all its houses, the unused ones empty.
        for (TownLayout &town : got->towns) {
            while (!town.houses.empty() && town.houses.back().npc_no == 0) {
                town.houses.pop_back();
            }
        }
        got->image.check_digit = wanted->image.check_digit;
        got->image.check_digit_half = wanted->image.check_digit_half;
        EXPECT_TRUE(SaveJsonWrite(*got) == SaveJsonWrite(*wanted));
    }
}
} // namespace
