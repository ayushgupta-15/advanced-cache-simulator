// Unit tests for Cache and Simulator. Expected values are hand-computed.
#include "../include/Simulator.h"
#include <cstdio>
#include <vector>

static int failures = 0;
static int checks   = 0;

#define CHECK_EQ(actual, expected)                                          \
    do {                                                                    \
        ++checks;                                                           \
        auto a_ = (actual); auto e_ = (expected);                           \
        if (a_ != e_) {                                                     \
            ++failures;                                                     \
            std::printf("  FAIL %s:%d  %s = %llu, expected %llu\n",         \
                        __FILE__, __LINE__, #actual,                        \
                        (unsigned long long)a_, (unsigned long long)e_);    \
        }                                                                   \
    } while (0)

// One set, `ways` ways, 64-byte blocks; block n lives at address n*64.
static Cache oneSet(uint32_t ways, ReplacementPolicy rp,
                    WritePolicy wp = WritePolicy::WRITE_BACK,
                    WriteAllocPolicy wap = WriteAllocPolicy::WRITE_ALLOCATE)
{
    return Cache("T", 64ull * ways, 64, ways, 1, rp, wp, wap);
}

static void runReads(Cache& c, const std::vector<int>& blocks) {
    uint64_t ts = 0;
    for (int b : blocks) c.read(uint64_t(b) * 64, ++ts);
}

static void test_direct_mapped_conflict() {
    std::puts("direct-mapped conflict");
    Cache c("T", 256, 64, 1, 1, ReplacementPolicy::LRU,
            WritePolicy::WRITE_BACK, WriteAllocPolicy::WRITE_ALLOCATE);
    // 4 sets: 0x000 and 0x100 both map to set 0 and keep evicting each other
    c.read(0x000, 1); c.read(0x100, 2); c.read(0x000, 3);
    CHECK_EQ(c.stats().readMisses, 3u);
    CHECK_EQ(c.stats().readHits,   0u);
    CHECK_EQ(c.stats().evictions,  2u);
    // a different set does not conflict
    c.read(0x040, 4); c.read(0x040, 5);
    CHECK_EQ(c.stats().readHits, 1u);
}

static void test_lru_vs_fifo() {
    std::puts("LRU vs FIFO on A B A C A B");
    const std::vector<int> seq = {0, 1, 0, 2, 0, 1};
    Cache lru = oneSet(2, ReplacementPolicy::LRU);
    runReads(lru, seq);
    // A m, B m, A h, C m (evict B), A h, B m (evict C)
    CHECK_EQ(lru.stats().readHits,   2u);
    CHECK_EQ(lru.stats().readMisses, 4u);

    Cache fifo = oneSet(2, ReplacementPolicy::FIFO);
    runReads(fifo, seq);
    // A m, B m, A h, C m (evict A), A m (evict B), B m (evict C)
    CHECK_EQ(fifo.stats().readHits,   1u);
    CHECK_EQ(fifo.stats().readMisses, 5u);
}

static void test_belady_anomaly() {
    std::puts("FIFO Belady's anomaly");
    const std::vector<int> seq = {1, 2, 3, 4, 1, 2, 5, 1, 2, 3, 4, 5};
    Cache three = oneSet(3, ReplacementPolicy::FIFO);
    runReads(three, seq);
    CHECK_EQ(three.stats().readMisses, 9u);
    Cache four = oneSet(4, ReplacementPolicy::FIFO);
    runReads(four, seq);
    CHECK_EQ(four.stats().readMisses, 10u);   // more frames, more faults

    Cache lru4 = oneSet(4, ReplacementPolicy::LRU);   // LRU never does this
    runReads(lru4, seq);
    CHECK_EQ(lru4.stats().readMisses, 8u);
}

static void test_write_back_dirty_victim() {
    std::puts("write-back dirty victim");
    Cache c("T", 256, 64, 1, 1, ReplacementPolicy::LRU,
            WritePolicy::WRITE_BACK, WriteAllocPolicy::WRITE_ALLOCATE);
    AccessResult w = c.write(0x140, 1);           // set 1, tag 1, allocates dirty
    CHECK_EQ(w.hit ? 1u : 0u, 0u);
    AccessResult r = c.read(0x040, 2);            // set 1, tag 0, evicts it
    CHECK_EQ(r.evicted     ? 1u : 0u, 1u);
    CHECK_EQ(r.victimDirty ? 1u : 0u, 1u);
    CHECK_EQ(r.victimAddr, 0x140u);               // address rebuilt from tag+set
    CHECK_EQ(c.stats().dirtyEvict, 1u);
}

static void test_write_through_stays_clean() {
    std::puts("write-through never dirties a line");
    Cache c = oneSet(1, ReplacementPolicy::LRU, WritePolicy::WRITE_THROUGH);
    c.read(0, 1);
    c.write(0, 2);                                // hit
    AccessResult r = c.read(64, 3);               // evicts block 0
    CHECK_EQ(r.evicted     ? 1u : 0u, 1u);
    CHECK_EQ(r.victimDirty ? 1u : 0u, 0u);
}

static void test_no_write_allocate() {
    std::puts("no-write-allocate");
    Cache c = oneSet(2, ReplacementPolicy::LRU, WritePolicy::WRITE_BACK,
                     WriteAllocPolicy::NO_WRITE_ALLOCATE);
    c.write(0, 1);                                // miss, not installed
    AccessResult r = c.read(0, 2);
    CHECK_EQ(r.hit ? 1u : 0u, 0u);
    CHECK_EQ(c.stats().writeMisses, 1u);
}

static void test_random_is_reproducible() {
    std::puts("RANDOM with a fixed seed");
    std::vector<int> seq;
    for (int i = 0; i < 400; ++i) seq.push_back((i * 7) % 11);
    Cache a("T", 256, 64, 4, 1, ReplacementPolicy::RANDOM,
            WritePolicy::WRITE_BACK, WriteAllocPolicy::WRITE_ALLOCATE, 42);
    Cache b("T", 256, 64, 4, 1, ReplacementPolicy::RANDOM,
            WritePolicy::WRITE_BACK, WriteAllocPolicy::WRITE_ALLOCATE, 42);
    runReads(a, seq); runReads(b, seq);
    CHECK_EQ(a.stats().readHits, b.stats().readHits);
    CHECK_EQ(a.stats().evictions, b.stats().evictions);
}

static SimConfig tinyConfig() {
    SimConfig c;
    c.l1Size = 64;  c.l1Assoc = 1; c.l1Block = 64; c.l1Latency = 1;
    c.l2Size = 256; c.l2Assoc = 4; c.l2Block = 64; c.l2Latency = 10;
    c.memLatency = 100;
    return c;
}

static void test_simulator_writeback_path() {
    std::puts("simulator: dirty L1 victim reaches L2, L2 fill stays clean");
    Simulator sim(tinyConfig());
    // W 0   : L1 miss (1) + L2 read miss (10+100)                  = 111
    // R 64  : L1 miss (1) + write-back to L2 (10) + L2 miss (110)  = 121
    SimResult r = sim.run({{'W', 0}, {'R', 64}}, ReplacementPolicy::LRU, "LRU");
    CHECK_EQ(r.totalCycles, 232u);
    CHECK_EQ(r.l1Stats.dirtyEvict, 1u);
    CHECK_EQ(r.l2Stats.wbReceived, 1u);
    CHECK_EQ(r.l2Stats.writes,     0u);   // the fill was a read, not a write
    CHECK_EQ(r.memWrites,          0u);   // L2 is large enough to hold both
}

static void test_simulator_write_through() {
    std::puts("simulator: write-through pays for the DRAM write");
    SimConfig c = tinyConfig();
    c.writePolicy = WritePolicy::WRITE_THROUGH;
    Simulator sim(c);
    // R 0 : L1 miss (1) + L2 miss (110)                = 111
    // W 0 : L1 hit (1) + L2 write (10) + DRAM (100)    = 111
    SimResult r = sim.run({{'R', 0}, {'W', 0}}, ReplacementPolicy::LRU, "LRU");
    CHECK_EQ(r.totalCycles, 222u);
    CHECK_EQ(r.memWrites,   1u);
    CHECK_EQ(r.l1Stats.dirtyEvict, 0u);
}

int main() {
    test_direct_mapped_conflict();
    test_lru_vs_fifo();
    test_belady_anomaly();
    test_write_back_dirty_victim();
    test_write_through_stays_clean();
    test_no_write_allocate();
    test_random_is_reproducible();
    test_simulator_writeback_path();
    test_simulator_write_through();

    std::printf("\n%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
