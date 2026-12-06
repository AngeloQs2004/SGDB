#include "minidb/buffer/buffer_pool_manager.hpp"

#include <gtest/gtest.h>

#include <vector>

#include "minidb/buffer/lru_replacer.hpp"
#include "minidb/common/serialization.hpp"
#include "test_helpers.hpp"

namespace minidb {
namespace {

using testing::TempDatabase;

// --- LruReplacer -----------------------------------------------------------

TEST(LruReplacerTest, EvictsTheLeastRecentlyUsedFrame) {
    LruReplacer replacer;
    for (FrameId i = 0; i < 3; ++i) {
        replacer.SetEvictable(i, true);
        replacer.RecordAccess(i);
    }
    // El orden de acceso fue 0, 1, 2, así que 0 es el más antiguo.
    EXPECT_EQ(replacer.Evict(), std::optional<FrameId>{0});
    EXPECT_EQ(replacer.Evict(), std::optional<FrameId>{1});
    EXPECT_EQ(replacer.Evict(), std::optional<FrameId>{2});
    EXPECT_EQ(replacer.Evict(), std::nullopt);
}

TEST(LruReplacerTest, RecordAccessRefreshesRecency) {
    LruReplacer replacer;
    for (FrameId i = 0; i < 3; ++i) {
        replacer.SetEvictable(i, true);
        replacer.RecordAccess(i);
    }
    replacer.RecordAccess(0);  // 0 pasa a ser el más reciente, así que ahora 1 es el más antiguo

    EXPECT_EQ(replacer.Evict(), std::optional<FrameId>{1});
    EXPECT_EQ(replacer.Evict(), std::optional<FrameId>{2});
    EXPECT_EQ(replacer.Evict(), std::optional<FrameId>{0});
}

TEST(LruReplacerTest, NonEvictableFramesAreNeverVictims) {
    LruReplacer replacer;
    replacer.SetEvictable(0, true);
    replacer.SetEvictable(1, true);
    replacer.SetEvictable(0, false);  // el frame 0 queda fijado

    EXPECT_EQ(replacer.Size(), 1u);
    EXPECT_EQ(replacer.Evict(), std::optional<FrameId>{1});
    EXPECT_EQ(replacer.Evict(), std::nullopt);
}

TEST(LruReplacerTest, SetEvictableIsIdempotent) {
    LruReplacer replacer;
    replacer.SetEvictable(0, true);
    replacer.SetEvictable(0, true);
    EXPECT_EQ(replacer.Size(), 1u);

    replacer.SetEvictable(0, false);
    replacer.SetEvictable(0, false);
    EXPECT_EQ(replacer.Size(), 0u);
}

// --- BufferPoolManager -----------------------------------------------------

class BufferPoolTest : public ::testing::Test {
protected:
    static constexpr std::size_t kFrames = 4;

    BufferPoolTest() : temp_("buffer"), disk_(temp_.Path()), pool_(disk_, kFrames) {}

    /// Reserva una página y escribe en ella un valor reconocible.
    PageId MakePage(std::uint32_t marker) {
        PageId page_id = kInvalidPageId;
        auto data = pool_.NewPage(page_id);
        serialization::WriteU32(data, 0, marker);
        pool_.UnpinPage(page_id, true);
        return page_id;
    }

    [[nodiscard]] std::uint32_t ReadMarker(PageId page_id) {
        auto data = pool_.FetchPage(page_id);
        const std::uint32_t marker = serialization::ReadU32(data, 0);
        pool_.UnpinPage(page_id, false);
        return marker;
    }

    TempDatabase temp_;
    DiskManager disk_;
    BufferPoolManager pool_;
};

TEST_F(BufferPoolTest, PoolIsLimitedToConfiguredFrames) {
    EXPECT_EQ(pool_.FrameCount(), kFrames);
}

TEST_F(BufferPoolTest, NewPageReturnsAZeroedPinnedPage) {
    PageId page_id = kInvalidPageId;
    auto data = pool_.NewPage(page_id);

    EXPECT_NE(page_id, kInvalidPageId);
    EXPECT_EQ(pool_.GetPinCount(page_id), 1u);
    for (std::byte value : data) {
        EXPECT_EQ(value, std::byte{0});
    }
    pool_.UnpinPage(page_id, false);
}

TEST_F(BufferPoolTest, ResidentPageIsAHitAndCausesNoDiskRead) {
    const PageId page_id = MakePage(0xAAAA);
    const auto reads_before = pool_.Statistics().disk_reads;

    EXPECT_EQ(ReadMarker(page_id), 0xAAAAu);

    EXPECT_EQ(pool_.Statistics().disk_reads, reads_before);  // servida desde RAM
    EXPECT_GT(pool_.Statistics().hits, 0u);
}

TEST_F(BufferPoolTest, EvictedPageIsAMissAndIsReadBackFromDisk) {
    const PageId first = MakePage(0x1111);
    // Se tocan más páginas que frames, lo que obliga a expulsar `first`.
    for (std::size_t i = 0; i < kFrames + 2; ++i) {
        (void)MakePage(static_cast<std::uint32_t>(0x2000 + i));
    }
    const auto misses_before = pool_.Statistics().misses;

    EXPECT_EQ(ReadMarker(first), 0x1111u);

    EXPECT_GT(pool_.Statistics().misses, misses_before);
    EXPECT_GT(pool_.Statistics().evictions, 0u);
}

TEST_F(BufferPoolTest, PinCountRisesAndFalls) {
    const PageId page_id = MakePage(1);

    (void)pool_.FetchPage(page_id);
    EXPECT_EQ(pool_.GetPinCount(page_id), 1u);
    (void)pool_.FetchPage(page_id);
    EXPECT_EQ(pool_.GetPinCount(page_id), 2u);

    EXPECT_TRUE(pool_.UnpinPage(page_id, false));
    EXPECT_EQ(pool_.GetPinCount(page_id), 1u);
    EXPECT_TRUE(pool_.UnpinPage(page_id, false));
    EXPECT_EQ(pool_.GetPinCount(page_id), 0u);
    EXPECT_TRUE(pool_.AllPagesUnpinned());
}

TEST_F(BufferPoolTest, UnpinningAnUnpinnedPageThrows) {
    const PageId page_id = MakePage(1);
    EXPECT_FALSE(pool_.UnpinPage(9999, false));  // no residente: se informa, no es fatal
    EXPECT_THROW(pool_.UnpinPage(page_id, false), StorageError);
}

// La garantía central del criterio: una página modificada debe llegar al disco
// antes de que su frame se entregue a otro.
TEST_F(BufferPoolTest, DirtyPageIsWrittenBeforeEviction) {
    const PageId target = MakePage(0xCAFE);
    const auto writes_before = pool_.Statistics().disk_writes;

    // Se llena el pool con otras páginas para que `target` tenga que ser expulsada.
    std::vector<PageId> others;
    for (std::size_t i = 0; i < kFrames; ++i) {
        others.push_back(MakePage(static_cast<std::uint32_t>(i)));
    }

    EXPECT_GT(pool_.Statistics().disk_writes, writes_before);
    EXPECT_EQ(pool_.GetPinCount(target), 0u);

    // Se vuelve a leer: el valor sobrevivió solo porque la expulsión lo escribió.
    EXPECT_EQ(ReadMarker(target), 0xCAFEu);
}

TEST_F(BufferPoolTest, DirtyFlagIsNotLostWhenAnotherReaderUnpinsClean) {
    const PageId page_id = MakePage(1);

    auto writer = pool_.FetchPage(page_id);
    serialization::WriteU32(writer, 0, 0xBEEF);
    (void)pool_.FetchPage(page_id);

    pool_.UnpinPage(page_id, true);   // el escritor informa el cambio
    pool_.UnpinPage(page_id, false);  // un lector desfija sin cambios

    pool_.FlushAllPages();
    // Se fuerza la salida de la página de la RAM y se lee del disco.
    for (std::size_t i = 0; i < kFrames + 1; ++i) {
        (void)MakePage(static_cast<std::uint32_t>(i));
    }
    EXPECT_EQ(ReadMarker(page_id), 0xBEEFu);
}

TEST_F(BufferPoolTest, PinnedPageIsNeverEvicted) {
    std::vector<PageId> pinned;
    for (std::size_t i = 0; i < kFrames; ++i) {
        PageId page_id = kInvalidPageId;
        (void)pool_.NewPage(page_id);  // se deja fijada a propósito
        pinned.push_back(page_id);
    }

    // Todos los frames están fijados, así que no hay víctima y el pool debe decirlo
    // en lugar de expulsar algo que prometió conservar.
    PageId overflow = kInvalidPageId;
    EXPECT_THROW((void)pool_.NewPage(overflow), StorageError);
    EXPECT_THROW((void)pool_.FetchPage(pinned[0] + 100), StorageError);

    for (PageId page_id : pinned) {
        EXPECT_EQ(pool_.GetPinCount(page_id), 1u);
        pool_.UnpinPage(page_id, false);
    }
}

TEST_F(BufferPoolTest, EvictionFollowsLruOrder) {
    std::vector<PageId> pages;
    for (std::size_t i = 0; i < kFrames; ++i) {
        pages.push_back(MakePage(static_cast<std::uint32_t>(0x100 + i)));
    }
    // Se tocan todas las páginas menos la primera, que queda como la usada menos recientemente.
    for (std::size_t i = 1; i < pages.size(); ++i) {
        EXPECT_EQ(ReadMarker(pages[i]), 0x100u + i);
    }

    const PageId newcomer = MakePage(0x999);
    EXPECT_EQ(pool_.GetPinCount(pages[0]), 0u);

    // La página más antigua salió de la RAM; las demás siguen residentes.
    const auto reads_before = pool_.Statistics().disk_reads;
    for (std::size_t i = 1; i < pages.size(); ++i) {
        (void)ReadMarker(pages[i]);
    }
    EXPECT_EQ(pool_.Statistics().disk_reads, reads_before);
    EXPECT_EQ(ReadMarker(newcomer), 0x999u);
}

TEST_F(BufferPoolTest, FlushPageWritesWithoutEvicting) {
    PageId page_id = kInvalidPageId;
    auto data = pool_.NewPage(page_id);
    serialization::WriteU32(data, 0, 0x5555);
    pool_.UnpinPage(page_id, true);

    EXPECT_TRUE(pool_.FlushPage(page_id));
    EXPECT_FALSE(pool_.FlushPage(4242));  // no residente

    // Sigue en RAM: leerla no provoca una lectura de disco.
    const auto reads_before = pool_.Statistics().disk_reads;
    EXPECT_EQ(ReadMarker(page_id), 0x5555u);
    EXPECT_EQ(pool_.Statistics().disk_reads, reads_before);
}

TEST_F(BufferPoolTest, FlushAllPagesPersistsEverything) {
    std::vector<PageId> pages;
    for (std::size_t i = 0; i < kFrames; ++i) {
        pages.push_back(MakePage(static_cast<std::uint32_t>(0x70 + i)));
    }
    pool_.FlushAllPages();

    // Se leen las páginas directamente del disco, sin pasar por el pool.
    std::array<std::byte, kPageSize> raw{};
    for (std::size_t i = 0; i < pages.size(); ++i) {
        disk_.ReadPage(pages[i], raw);
        EXPECT_EQ(serialization::ReadU32(raw, 0), 0x70u + i);
    }
}

TEST_F(BufferPoolTest, DeletePageFreesTheFrameAndTheDiskPage) {
    const PageId page_id = MakePage(1);
    const PageId freed = page_id;

    EXPECT_TRUE(pool_.DeletePage(freed));
    EXPECT_EQ(pool_.GetPinCount(freed), 0u);
    EXPECT_EQ(disk_.FreePageHead(), freed);

    // La página vuelve directamente de la lista libre.
    PageId reused = kInvalidPageId;
    (void)pool_.NewPage(reused);
    EXPECT_EQ(reused, freed);
    pool_.UnpinPage(reused, false);
}

TEST_F(BufferPoolTest, DeletePageRefusesWhilePinned) {
    PageId page_id = kInvalidPageId;
    (void)pool_.NewPage(page_id);

    EXPECT_FALSE(pool_.DeletePage(page_id));
    pool_.UnpinPage(page_id, false);
    EXPECT_TRUE(pool_.DeletePage(page_id));
}

// Una carga más grande que el pool: cada página debe leerse bien, lo que solo
// ocurre si la expulsión y la escritura de vuelta son correctas.
TEST_F(BufferPoolTest, WorkloadLargerThanThePoolStaysCorrect) {
    constexpr std::uint32_t kPages = 60;
    std::vector<PageId> pages;
    for (std::uint32_t i = 0; i < kPages; ++i) {
        pages.push_back(MakePage(0xD000 + i));
    }

    for (std::uint32_t i = 0; i < kPages; ++i) {
        EXPECT_EQ(ReadMarker(pages[i]), 0xD000u + i);
    }
    EXPECT_GT(pool_.Statistics().evictions, 0u);
    EXPECT_TRUE(pool_.AllPagesUnpinned());
}

TEST_F(BufferPoolTest, DataSurvivesReopeningThroughANewPool) {
    std::vector<PageId> pages;
    for (std::uint32_t i = 0; i < 10; ++i) {
        pages.push_back(MakePage(0xE000 + i));
    }
    pool_.FlushAllPages();

    BufferPoolManager reopened(disk_, kFrames);
    for (std::uint32_t i = 0; i < pages.size(); ++i) {
        auto data = reopened.FetchPage(pages[i]);
        EXPECT_EQ(serialization::ReadU32(data, 0), 0xE000u + i);
        reopened.UnpinPage(pages[i], false);
    }
}

TEST_F(BufferPoolTest, RejectsAZeroFramePool) {
    EXPECT_THROW(BufferPoolManager(disk_, 0), StorageError);
}

// --- PageGuard -------------------------------------------------------------

TEST_F(BufferPoolTest, GuardUnpinsWhenItGoesOutOfScope) {
    PageId page_id = kInvalidPageId;
    {
        PageGuard guard = NewGuarded(pool_, page_id);
        EXPECT_EQ(pool_.GetPinCount(page_id), 1u);
        guard.MarkDirty();
    }
    EXPECT_EQ(pool_.GetPinCount(page_id), 0u);
    EXPECT_TRUE(pool_.AllPagesUnpinned());
}

TEST_F(BufferPoolTest, GuardUnpinsWhenAnExceptionUnwindsTheStack) {
    const PageId page_id = MakePage(0x1234);

    try {
        PageGuard guard = FetchGuarded(pool_, page_id);
        EXPECT_EQ(pool_.GetPinCount(page_id), 1u);
        throw QueryError("fallo simulado a mitad de una operación");
    } catch (const QueryError&) {
    }

    EXPECT_EQ(pool_.GetPinCount(page_id), 0u);
    EXPECT_TRUE(pool_.AllPagesUnpinned());
}

TEST_F(BufferPoolTest, GuardMarksThePageDirtySoChangesSurvive) {
    PageId page_id = kInvalidPageId;
    {
        PageGuard guard = NewGuarded(pool_, page_id);
        serialization::WriteU32(guard.Data(), 0, 0xABCD);
        guard.MarkDirty();
    }
    for (std::size_t i = 0; i < kFrames + 1; ++i) {
        (void)MakePage(static_cast<std::uint32_t>(i));
    }
    EXPECT_EQ(ReadMarker(page_id), 0xABCDu);
}

TEST_F(BufferPoolTest, MovedGuardUnpinsExactlyOnce) {
    PageId page_id = kInvalidPageId;
    {
        PageGuard first = NewGuarded(pool_, page_id);
        PageGuard second = std::move(first);
        EXPECT_EQ(pool_.GetPinCount(page_id), 1u);
    }
    EXPECT_EQ(pool_.GetPinCount(page_id), 0u);
}

}  // namespace
}  // namespace minidb

// ---------------------------------------------------------------------------
// Concurrencia (agregada para el servidor multihilo)
// ---------------------------------------------------------------------------
#include <atomic>
#include <chrono>
#include <thread>

namespace minidb {
namespace {

TEST(BufferPoolConcurrencyTest, ManyReadersSeeTheCorrectBytesWhileEvicting) {
    testing::TempDatabase temp("concurrent_readers");
    DiskManager disk(temp.Path());
    BufferPoolManager pool(disk, 8);  // muchos menos frames que páginas: obliga a expulsar

    constexpr int kPages = 64;
    std::vector<PageId> ids;
    for (int i = 0; i < kPages; ++i) {
        PageId id = kInvalidPageId;
        auto data = pool.NewPage(id);
        data[16] = static_cast<std::byte>(i);
        data[kPageSize - 1] = static_cast<std::byte>(i);
        pool.UnpinPage(id, true);
        ids.push_back(id);
    }
    pool.FlushAllPages();
    pool.SetFetchTimeout(std::chrono::milliseconds(5000));

    std::atomic<int> wrong{0};
    std::atomic<int> errors{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&, t] {
            for (int round = 0; round < 400; ++round) {
                const int index = (round * 7 + t * 13) % kPages;
                try {
                    PageGuard guard = FetchGuarded(pool, ids[static_cast<std::size_t>(index)]);
                    if (guard.Data()[16] != static_cast<std::byte>(index) ||
                        guard.Data()[kPageSize - 1] != static_cast<std::byte>(index)) {
                        ++wrong;
                    }
                } catch (const std::exception&) {
                    ++errors;
                }
            }
        });
    }
    for (auto& thread : threads) {
        thread.join();
    }
    EXPECT_EQ(wrong.load(), 0);
    EXPECT_EQ(errors.load(), 0);
    EXPECT_TRUE(pool.AllPagesUnpinned());
}

TEST(BufferPoolConcurrencyTest, FetchWaitsForAFrameInsteadOfFailing) {
    testing::TempDatabase temp("fetch_waits");
    DiskManager disk(temp.Path());
    BufferPoolManager pool(disk, 1);  // un solo frame

    PageId a = kInvalidPageId;
    PageId b = kInvalidPageId;
    (void)pool.NewPage(a);
    pool.UnpinPage(a, true);
    (void)pool.NewPage(b);
    pool.UnpinPage(b, true);
    pool.SetFetchTimeout(std::chrono::milliseconds(3000));

    // Este hilo fijó el único frame; un segundo hilo debe esperarlo.
    PageGuard held = FetchGuarded(pool, a);
    std::atomic<bool> done{false};
    std::thread waiter([&] {
        PageGuard other = FetchGuarded(pool, b);
        done = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    EXPECT_FALSE(done.load());
    {
        PageGuard release = std::move(held);  // desfijar -> despierta al que espera
    }
    waiter.join();
    EXPECT_TRUE(done.load());
}

TEST(BufferPoolConcurrencyTest, WaitIsBoundedSoItCannotDeadlock) {
    testing::TempDatabase temp("fetch_timeout");
    DiskManager disk(temp.Path());
    BufferPoolManager pool(disk, 1);

    PageId a = kInvalidPageId;
    PageId b = kInvalidPageId;
    (void)pool.NewPage(a);
    pool.UnpinPage(a, true);
    (void)pool.NewPage(b);
    pool.UnpinPage(b, true);
    pool.SetFetchTimeout(std::chrono::milliseconds(150));

    PageGuard held = FetchGuarded(pool, a);  // nunca se libera durante la espera
    const auto start = std::chrono::steady_clock::now();
    EXPECT_THROW((void)pool.FetchPage(b), StorageError);
    const auto waited = std::chrono::steady_clock::now() - start;
    EXPECT_GE(waited, std::chrono::milliseconds(100));
}

}  // namespace
}  // namespace minidb
