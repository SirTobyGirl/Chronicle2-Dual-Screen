#include "ps2_save.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string_view>

#include "userdata.hpp"

namespace {
using Bytes = std::span<const std::byte>;

constexpr std::size_t kEntryBytes = 512; // a directory entry, on a card and in a .psu
constexpr std::size_t kClusterBytes = 1024;

template <typename T>
T Get(Bytes bytes, std::size_t at) {
    T value{};
    if (at <= bytes.size() && bytes.size() - at >= sizeof(T)) {
        std::memcpy(&value, bytes.data() + at, sizeof(T));
    }
    return value;
}

std::string Name(Bytes bytes, std::size_t at, std::size_t size) {
    const char *text = reinterpret_cast<const char *>(bytes.data() + at);
    return {text, std::find(text, text + size, '\0')};
}

bool StartsWith(Bytes bytes, std::string_view text) {
    return bytes.size() >= text.size() && std::memcmp(bytes.data(), text.data(), text.size()) == 0;
}

struct Entry {
    static constexpr std::uint16_t kFile = 0x10, kDirectory = 0x20, kExists = 0x8000;

    std::uint16_t mode = 0;
    std::uint32_t length = 0;
    std::uint32_t cluster = 0;
    std::string   name;

    bool Is(std::uint16_t kind) const { return (mode & kExists) != 0 && (mode & kind) != 0; }
};

Entry ReadEntry(Bytes bytes, std::size_t at) {
    if (at > bytes.size() || bytes.size() - at < kEntryBytes) {
        return {};
    }
    return {.mode = Get<std::uint16_t>(bytes, at), .length = Get<std::uint32_t>(bytes, at + 4), .cluster = Get<std::uint32_t>(bytes, at + 0x10), .name = Name(bytes, at + 0x40, 32)};
}

// Every save of the game has the same size and begins with its version; its icons and other games' files do not.
void Take(const std::string &name, Bytes bytes, std::vector<Ps2Save> &saves) {
    if (bytes.size() == kPs2SaveBytes && StartsWith(bytes, "dc2Ver")) {
        saves.push_back({
            .name = name, .bytes = {bytes.begin(), bytes.end()}
        });
    }
}

// A whole memory card, as emulators keep it: with or without the 16 check bytes after each page.
class Card {
public:
    static constexpr std::string_view kMagic = "Sony PS2 Memory Card Format ";

    explicit Card(Bytes file) : file_(file), page_(Get<std::uint16_t>(file, 0x28)), pages_(Get<std::uint16_t>(file, 0x2A)), clusters_(Get<std::uint32_t>(file, 0x30)), first_(Get<std::uint32_t>(file, 0x34)), root_(Get<std::uint32_t>(file, 0x3C)) {
        const std::uint64_t pages = std::uint64_t{clusters_} * pages_;
        stride_ = file.size() >= pages * (page_ + 16U) ? page_ + 16U : page_;
        good_ = page_ == 512 && pages_ == 2 && clusters_ != 0 && file.size() >= pages * stride_;
    }

    std::vector<Ps2Save> Saves() const {
        std::vector<Ps2Save> saves;
        if (!good_) {
            return saves;
        }
        for (const Entry &save : Directory(root_, ReadEntry(File(root_, kEntryBytes), 0).length)) {
            if (!save.Is(Entry::kDirectory) || save.name == "." || save.name == "..") {
                continue;
            }
            for (const Entry &file : Directory(save.cluster, save.length)) {
                if (file.Is(Entry::kFile) && file.length == kPs2SaveBytes) {
                    Take(file.name, File(file.cluster, file.length), saves);
                }
            }
        }
        return saves;
    }

private:
    // A cluster by its number on the card; empty past its end.
    std::vector<std::byte> Cluster(std::uint64_t number) const {
        std::vector<std::byte> bytes;
        if (number < clusters_) {
            for (std::uint64_t page = number * pages_; page < (number + 1) * pages_; ++page) {
                const Bytes part = file_.subspan(static_cast<std::size_t>(page * stride_), page_);
                bytes.insert(bytes.end(), part.begin(), part.end());
            }
        }
        return bytes;
    }

    // The cluster after this one in its file, through the card's two levels of tables; nothing at the end.
    std::optional<std::uint32_t> Next(std::uint32_t cluster) const {
        constexpr std::uint32_t kTable = kClusterBytes / 4;
        const std::uint32_t     table = cluster / kTable;
        if (table / kTable >= 32) {
            return std::nullopt;
        }
        const auto middle = Cluster(Get<std::uint32_t>(file_, 0x50 + (std::size_t{table / kTable} * 4)));
        const auto last = Cluster(Get<std::uint32_t>(middle, std::size_t{table % kTable} * 4));
        const auto next = Get<std::uint32_t>(last, std::size_t{cluster % kTable} * 4);
        if ((next & 0x80000000U) == 0 || next == 0xFFFFFFFFU) {
            return std::nullopt;
        }
        return next & 0x7FFFFFFFU;
    }

    // So many bytes of the file that starts at a cluster; fewer when its chain is broken.
    std::vector<std::byte> File(std::uint32_t cluster, std::size_t size) const {
        std::vector<std::byte>       bytes;
        std::optional<std::uint32_t> at = cluster;
        while (at && bytes.size() < size) {
            const auto part = Cluster(std::uint64_t{first_} + *at);
            if (part.empty()) {
                break;
            }
            bytes.insert(bytes.end(), part.begin(), part.end());
            at = Next(*at);
        }
        bytes.resize(std::min(bytes.size(), size));
        return bytes;
    }

    // A directory's length counts its entries. The root's is in its own first entry, any other's in the directory it is in.
    std::vector<Entry> Directory(std::uint32_t cluster, std::size_t count) const {
        const auto         bytes = File(cluster, std::min<std::size_t>(count, 4096) * kEntryBytes);
        std::vector<Entry> entries;
        for (std::size_t at = 0; at + kEntryBytes <= bytes.size(); at += kEntryBytes) {
            entries.push_back(ReadEntry(bytes, at));
        }
        return entries;
    }

    Bytes         file_;
    std::uint32_t page_, pages_, clusters_, first_, root_;
    std::uint32_t stride_ = 0;
    bool          good_ = false;
};

// uLaunchELF's .psu: the directory's entry, then each file's with its bytes after it, filled up to 1024.
std::vector<Ps2Save> PsuSaves(Bytes file) {
    std::vector<Ps2Save> saves;
    const Entry          directory = ReadEntry(file, 0);
    std::size_t          at = kEntryBytes;
    for (std::uint32_t i = 0; i < directory.length && at < file.size(); ++i) {
        const Entry entry = ReadEntry(file, at);
        at += kEntryBytes;
        if (!entry.Is(Entry::kFile)) {
            continue; // "." and ".."
        }
        if (at > file.size() || file.size() - at < entry.length) {
            break;
        }
        Take(entry.name, file.subspan(at, entry.length), saves);
        at += (std::size_t{entry.length} + 1023) / 1024 * 1024;
    }
    return saves;
}

// Haruhiko Okumura's LZARI, which packs a .max: arithmetic coding of characters and of matches in the last 4096 bytes.
class Lzari {
public:
    explicit Lzari(Bytes in) : in_(in) {
        for (int symbol = kSymbols; symbol >= 1; --symbol) {
            symbol_of_[symbol - 1] = symbol;
            code_of_[symbol] = symbol - 1;
            count_[symbol] = 1;
            sum_[symbol - 1] = sum_[symbol] + 1;
        }
        for (int i = kWindow; i >= 1; --i) {
            place_[i - 1] = place_[i] + (10000 / (i + 200));
        }
        for (int i = 0; i < kBits + 2; ++i) {
            value_ = (value_ * 2) + Bit();
        }
    }

    // Empty when the packed bytes run out before that many come out.
    std::vector<std::byte> Unpack(std::size_t size) {
        std::vector<std::byte>         out;
        std::array<std::byte, kWindow> window;
        window.fill(std::byte{' '});
        std::uint32_t at = kWindow - kLongest;
        const auto    Put = [&](std::byte byte) {
            out.push_back(byte);
            window[at++ % kWindow] = byte;
        };
        while (out.size() < size) {
            if (past_ > 64) {
                return {};
            }
            if (const int code = Character(); code < 256) {
                Put(static_cast<std::byte>(code));
            } else {
                const std::uint32_t from = at - static_cast<std::uint32_t>(Position()) - 1;
                for (int i = 0; i < code - 255 + kShortest && out.size() < size; ++i) {
                    Put(window[(from + static_cast<std::uint32_t>(i)) % kWindow]);
                }
            }
        }
        return out;
    }

private:
    static constexpr int           kWindow = 4096, kLongest = 60, kShortest = 2, kBits = 15;
    static constexpr int           kSymbols = 256 - kShortest + kLongest;
    static constexpr std::uint32_t kQuarter = 1U << kBits;

    std::uint32_t Bit() {
        const std::size_t at = bit_++;
        if (at / 8 >= in_.size()) {
            ++past_;
            return 0;
        }
        return (static_cast<std::uint32_t>(in_[at / 8]) >> (7 - (at % 8))) & 1U;
    }

    // Where the coded value falls among sums that descend: the first from 1 that is not above it.
    template <std::size_t Size>
    int Find(const std::array<std::uint32_t, Size> &sums) const {
        const std::uint32_t wanted = (((value_ - low_ + 1) * sums[0]) - 1) / (high_ - low_);
        int                 from = 1, to = static_cast<int>(Size) - 1;
        while (from < to) {
            const int middle = (from + to) / 2;
            if (sums[static_cast<std::size_t>(middle)] > wanted) {
                from = middle + 1;
            } else {
                to = middle;
            }
        }
        return from;
    }

    template <std::size_t Size>
    void Narrow(const std::array<std::uint32_t, Size> &sums, int found) {
        const std::uint32_t range = high_ - low_;
        high_ = low_ + ((range * sums[static_cast<std::size_t>(found) - 1]) / sums[0]);
        low_ += (range * sums[static_cast<std::size_t>(found)]) / sums[0];
        while (true) {
            std::uint32_t less = 0;
            if (low_ >= 2 * kQuarter) {
                less = 2 * kQuarter;
            } else if (low_ >= kQuarter && high_ <= 3 * kQuarter) {
                less = kQuarter;
            } else if (high_ > 2 * kQuarter) {
                return;
            }
            low_ = (low_ - less) * 2;
            high_ = (high_ - less) * 2;
            value_ = ((value_ - less) * 2) + Bit();
        }
    }

    int Character() {
        const int symbol = Find(sum_);
        Narrow(sum_, symbol);
        const int code = code_of_[symbol];
        Seen(symbol);
        return code;
    }

    int Position() {
        const int found = Find(place_);
        Narrow(place_, found);
        return found - 1;
    }

    // The more often a symbol came, the earlier its place and the shorter its code.
    void Seen(int symbol) {
        if (sum_[0] >= kQuarter - 1) {
            std::uint32_t sum = 0;
            for (int i = kSymbols; i > 0; --i) {
                sum_[i] = sum;
                count_[i] = (count_[i] + 1) / 2;
                sum += count_[i];
            }
            sum_[0] = sum;
        }
        int to = symbol;
        while (count_[to] == count_[to - 1]) {
            --to;
        }
        if (to < symbol) {
            std::swap(code_of_[to], code_of_[symbol]);
            symbol_of_[code_of_[to]] = to;
            symbol_of_[code_of_[symbol]] = symbol;
        }
        ++count_[to];
        while (--to >= 0) {
            ++sum_[to];
        }
    }

    Bytes                                   in_;
    std::size_t                             bit_ = 0;
    int                                     past_ = 0; // bits read after the end
    std::uint32_t                           low_ = 0, high_ = 4 * kQuarter, value_ = 0;
    std::array<int, kSymbols>               symbol_of_{};
    std::array<int, kSymbols + 1>           code_of_{};
    std::array<std::uint32_t, kSymbols + 1> count_{}, sum_{};
    std::array<std::uint32_t, kWindow + 1>  place_{};
};

// Action Replay Max's .max: a header, then all files packed as one.
std::vector<Ps2Save> MaxSaves(Bytes file) {
    constexpr std::size_t kHeader = 0x5C;
    std::vector<Ps2Save>  saves;
    const auto            count = Get<std::uint32_t>(file, 0x54);
    const auto            size = Get<std::uint32_t>(file, 0x58);
    if (file.size() <= kHeader || size > 16 * 1024 * 1024) {
        return saves;
    }
    const auto  all = Lzari(file.subspan(kHeader)).Unpack(size);
    const Bytes bytes = all;
    std::size_t at = 0;
    for (std::uint32_t i = 0; i < count && at + 36 <= bytes.size(); ++i) {
        const auto length = Get<std::uint32_t>(bytes, at);
        const auto name = Name(bytes, at + 4, 32);
        at += 36;
        if (bytes.size() - at < length) {
            break;
        }
        Take(name, bytes.subspan(at, length), saves);
        at = ((at + length + 8 + 15) / 16 * 16) - 8;
    }
    return saves;
}
} // namespace

std::vector<Ps2Save> Ps2SavesIn(Bytes file) {
    if (file.size() > kPs2FileMaxBytes) {
        return {};
    }
    if (StartsWith(file, Card::kMagic)) {
        return Card(file).Saves();
    }
    if (StartsWith(file, "Ps2PowerSave")) {
        return MaxSaves(file);
    }
    std::vector<Ps2Save> saves;
    Take({}, file, saves);
    if (saves.empty() && ReadEntry(file, 0).Is(Entry::kDirectory)) {
        return PsuSaves(file);
    }
    return saves;
}

std::unique_ptr<SAVEDATA_FORMAT> Ps2SaveImage(const Ps2Save &save) {
    // On the PS2 a photo's record ends with a pointer of 4 bytes; here it has 8 and starts at a multiple of 8. All else is
    // laid out alike, so what follows the photos lies that much further on.
    constexpr std::size_t kPhotos = sizeof(CInventUserData::photo) / sizeof(USER_PICTURE_INFO);
    constexpr std::size_t kPs2Photo = 0x18, kPhotoFields = 0x14;
    constexpr std::size_t kFrom = offsetof(SAVEDATA_FORMAT, save_data) + offsetof(CSaveData, user_data) + offsetof(CUserDataManager, invent_data) + offsetof(CInventUserData, photo);
    constexpr std::size_t kShift = kPhotos * (sizeof(USER_PICTURE_INFO) - kPs2Photo);
    static_assert(offsetof(USER_PICTURE_INFO, image) >= kPhotoFields);
    static_assert(offsetof(SAVEDATA_FORMAT, save_data) == 0x80 && sizeof(SAVEDATA_FORMAT) == kPs2SaveBytes + kShift);
    if (save.bytes.size() != kPs2SaveBytes) {
        return nullptr;
    }
    auto             image = std::make_unique<SAVEDATA_FORMAT>();
    auto            *to = reinterpret_cast<std::byte *>(image.get());
    const std::byte *from = save.bytes.data();
    std::memcpy(to, from, kFrom);
    for (std::size_t i = 0; i < kPhotos; ++i) {
        std::memset(to + kFrom + (i * sizeof(USER_PICTURE_INFO)), 0, sizeof(USER_PICTURE_INFO));
        std::memcpy(to + kFrom + (i * sizeof(USER_PICTURE_INFO)), from + kFrom + (i * kPs2Photo), kPhotoFields);
    }
    constexpr std::size_t kRest = kFrom + (kPhotos * kPs2Photo);
    std::memcpy(to + kRest + kShift, from + kRest, kPs2SaveBytes - kRest);
    return image;
}
