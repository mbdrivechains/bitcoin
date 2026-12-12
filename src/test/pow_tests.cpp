// Copyright (c) 2015-present The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <chain.h>
#include <chainparams.h>
#include <consensus/consensus.h>
#include <pow.h>
#include <test/util/random.h>
#include <test/util/common.h>
#include <test/util/setup_common.h>
#include <util/chaintype.h>

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <utility>

BOOST_FIXTURE_TEST_SUITE(pow_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(asert_compact_targets)
{
    const auto params = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    // Published aserti3-2d run06, rows 1, 2 and 8 (anchor height 1, parent time 0).
    // https://download.bitcoincashnode.org/misc/data/asert/test_vectors/run06
    BOOST_CHECK_EQUAL(CalculateASERTTarget(0x1802aee8, 1200, 1, params), 0x1802aee8U);
    BOOST_CHECK_EQUAL(CalculateASERTTarget(0x1802aee8, 1310, 2, params), 0x1802ad91U);
    BOOST_CHECK_EQUAL(CalculateASERTTarget(0x1802aee8, 7099, 8, params), 0x1802b39cU);

    // On schedule, a half-life ahead, and a half-life behind.
    BOOST_CHECK_EQUAL(CalculateASERTTarget(0x19020000, 173400, 288, params), 0x19020000U);
    BOOST_CHECK_EQUAL(CalculateASERTTarget(0x19020000, 600, 288, params), 0x19010000U);
    BOOST_CHECK_EQUAL(CalculateASERTTarget(0x19020000, 346200, 288, params), 0x19040000U);
    BOOST_CHECK_EQUAL(CalculateASERTTarget(0x19020000, -4'000'000'000LL, 0, params), 0x01010000U);
    BOOST_CHECK_EQUAL(CalculateASERTTarget(0x19020000, 4'000'000'000LL, 0, params), 0x1d00ffffU);
    BOOST_CHECK_EQUAL(CalculateASERTTarget(0x1d80ffff, 600, 0, params), 0U);

    // Fractional scaling must preserve high bits even near a 255-bit limit.
    const auto wide = CreateChainParams(*m_node.args, ChainType::REGTEST)->GetConsensus();
    BOOST_CHECK_EQUAL(CalculateASERTTarget(0x207fffff, 600, 0, wide), 0x207fffffU);
    BOOST_CHECK_EQUAL(CalculateASERTTarget(0x207fffff, 600, 288, wide), 0x203fffffU);
}

BOOST_AUTO_TEST_CASE(asert_mainnet_activation)
{
    const auto params = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    constexpr int activation{987840};
    BOOST_CHECK(!params.EcashAsertActive(activation - 1));
    BOOST_CHECK(params.EcashAsertActive(activation));
    for (const auto network : {ChainType::TESTNET, ChainType::TESTNET4, ChainType::SIGNET, ChainType::REGTEST}) {
        BOOST_CHECK(!CreateChainParams(*m_node.args, network)->GetConsensus().ecash_asert_height);
    }

    // Before activation the two-day ECX rule still damps a 2x timespan to 8/7.
    CBlockIndex last;
    last.nHeight = activation - 288 - 1;
    last.nBits = 0x18070000;
    last.nTime = 2 * 288 * 600;
    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&last, 0, params), 0x18080000U);

    // Equal candidate heights on different branches use each branch's own anchor.
    for (const auto& [anchor_bits, doubled] : {std::pair{0x19020000U, 0x19040000U}, std::pair{0x19030000U, 0x19060000U}}) {
        CBlockIndex anchor_parent, anchor, first;
        anchor_parent.nHeight = activation - 2;
        anchor_parent.nTime = 1'700'000'000;
        anchor_parent.nBits = anchor_bits;
        anchor.nHeight = activation - 1;
        anchor.pprev = &anchor_parent;
        anchor.nBits = GetNextWorkRequired(&anchor_parent, nullptr, params);
        BOOST_REQUIRE_EQUAL(anchor.nBits, anchor_bits);

        // The last legacy spacing is already 2 days late. The first ASERT block doubles
        // the anchor target. One on-time block later the target stays doubled.
        anchor.nTime = anchor_parent.nTime + 600 + 172800;
        first.nHeight = activation;
        first.pprev = &anchor;
        first.nTime = anchor.nTime + 600;
        CBlockHeader candidate;
        first.nBits = GetNextWorkRequired(&anchor, &candidate, params);
        BOOST_CHECK_EQUAL(first.nBits, doubled);
        candidate.nTime = first.nTime + 172800;
        BOOST_CHECK_EQUAL(GetNextWorkRequired(&anchor, &candidate, params), doubled);
        BOOST_CHECK_EQUAL(GetNextWorkRequired(&first, &candidate, params), doubled);
    }
}

/* Test calculation of next difficulty target with no constraints applying */
BOOST_AUTO_TEST_CASE(get_next_work)
{
    const auto chainParams = CreateChainParams(*m_node.args, ChainType::MAIN);
    int64_t nLastRetargetTime = 1261130161; // Block #30240
    CBlockIndex pindexLast;
    pindexLast.nHeight = 32255;
    pindexLast.nTime = 1262152739;  // Block #32255
    pindexLast.nBits = 0x1d00ffff;

    // Here (and below): expected_nbits is calculated in
    // CalculateNextWorkRequired(); redoing the calculation here would be just
    // reimplementing the same code that is written in pow.cpp. Rather than
    // copy that code, we just hardcode the expected result.
    unsigned int expected_nbits = 0x1d00d86aU;
    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&pindexLast, nLastRetargetTime, chainParams->GetConsensus()), expected_nbits);
    BOOST_CHECK(PermittedDifficultyTransition(chainParams->GetConsensus(), pindexLast.nHeight+1, pindexLast.nBits, expected_nbits));
}

/* Test the constraint on the upper bound for next work */
BOOST_AUTO_TEST_CASE(get_next_work_pow_limit)
{
    const auto chainParams = CreateChainParams(*m_node.args, ChainType::MAIN);
    int64_t nLastRetargetTime = 1231006505; // Block #0
    CBlockIndex pindexLast;
    pindexLast.nHeight = 2015;
    pindexLast.nTime = 1233061996;  // Block #2015
    pindexLast.nBits = 0x1d00ffff;
    unsigned int expected_nbits = 0x1d00ffffU;
    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&pindexLast, nLastRetargetTime, chainParams->GetConsensus()), expected_nbits);
    BOOST_CHECK(PermittedDifficultyTransition(chainParams->GetConsensus(), pindexLast.nHeight+1, pindexLast.nBits, expected_nbits));
}

/* Test the constraint on the lower bound for actual time taken */
BOOST_AUTO_TEST_CASE(get_next_work_lower_limit_actual)
{
    const auto chainParams = CreateChainParams(*m_node.args, ChainType::MAIN);
    int64_t nLastRetargetTime = 1279008237; // Block #66528
    CBlockIndex pindexLast;
    pindexLast.nHeight = 68543;
    pindexLast.nTime = 1279297671;  // Block #68543
    pindexLast.nBits = 0x1c05a3f4;
    unsigned int expected_nbits = 0x1c0168fdU;
    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&pindexLast, nLastRetargetTime, chainParams->GetConsensus()), expected_nbits);
    BOOST_CHECK(PermittedDifficultyTransition(chainParams->GetConsensus(), pindexLast.nHeight+1, pindexLast.nBits, expected_nbits));
    // Test that reducing nbits further would not be a PermittedDifficultyTransition.
    unsigned int invalid_nbits = expected_nbits-1;
    BOOST_CHECK(!PermittedDifficultyTransition(chainParams->GetConsensus(), pindexLast.nHeight+1, pindexLast.nBits, invalid_nbits));
}

/* Test the constraint on the upper bound for actual time taken */
BOOST_AUTO_TEST_CASE(get_next_work_upper_limit_actual)
{
    const auto chainParams = CreateChainParams(*m_node.args, ChainType::MAIN);
    int64_t nLastRetargetTime = 1263163443; // NOTE: Not an actual block time
    CBlockIndex pindexLast;
    pindexLast.nHeight = 46367;
    pindexLast.nTime = 1269211443;  // Block #46367
    pindexLast.nBits = 0x1c387f6f;
    unsigned int expected_nbits = 0x1d00e1fdU;
    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&pindexLast, nLastRetargetTime, chainParams->GetConsensus()), expected_nbits);
    BOOST_CHECK(PermittedDifficultyTransition(chainParams->GetConsensus(), pindexLast.nHeight+1, pindexLast.nBits, expected_nbits));
    // Test that increasing nbits further would not be a PermittedDifficultyTransition.
    unsigned int invalid_nbits = expected_nbits+1;
    BOOST_CHECK(!PermittedDifficultyTransition(chainParams->GetConsensus(), pindexLast.nHeight+1, pindexLast.nBits, invalid_nbits));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_negative_target)
{
    const auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits;
    nBits = UintToArith256(consensus.powLimit).GetCompact(true);
    hash = uint256{1};
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_overflow_target)
{
    const auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits{~0x00800000U};
    hash = uint256{1};
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_too_easy_target)
{
    const auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits;
    arith_uint256 nBits_arith = UintToArith256(consensus.powLimit);
    nBits_arith *= 2;
    nBits = nBits_arith.GetCompact();
    hash = uint256{1};
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_biger_hash_than_target)
{
    const auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits;
    arith_uint256 hash_arith = UintToArith256(consensus.powLimit);
    nBits = hash_arith.GetCompact();
    hash_arith *= 2; // hash > nBits
    hash = ArithToUint256(hash_arith);
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_zero_target)
{
    const auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits;
    arith_uint256 hash_arith{0};
    nBits = hash_arith.GetCompact();
    hash = ArithToUint256(hash_arith);
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(GetBlockProofEquivalentTime_test)
{
    const auto chainParams = CreateChainParams(*m_node.args, ChainType::MAIN);
    std::vector<CBlockIndex> blocks(10000);
    for (int i = 0; i < 10000; i++) {
        blocks[i].pprev = i ? &blocks[i - 1] : nullptr;
        blocks[i].nHeight = i;
        blocks[i].nTime = 1269211443 + i * chainParams->GetConsensus().nPowTargetSpacing;
        blocks[i].nBits = 0x207fffff; /* target 0x7fffff000... */
        blocks[i].nChainWork = i ? blocks[i - 1].nChainWork + GetBlockProof(blocks[i - 1]) : arith_uint256(0);
    }

    for (int j = 0; j < 1000; j++) {
        CBlockIndex *p1 = &blocks[m_rng.randrange(10000)];
        CBlockIndex *p2 = &blocks[m_rng.randrange(10000)];
        CBlockIndex *p3 = &blocks[m_rng.randrange(10000)];

        int64_t tdiff = GetBlockProofEquivalentTime(*p1, *p2, *p3, chainParams->GetConsensus());
        BOOST_CHECK_EQUAL(tdiff, p1->GetBlockTime() - p2->GetBlockTime());
    }
}

void sanity_check_chainparams(const ArgsManager& args, ChainType chain_type)
{
    const auto chainParams = CreateChainParams(args, chain_type);
    const auto consensus = chainParams->GetConsensus();

    // hash genesis is correct
    BOOST_CHECK_EQUAL(consensus.hashGenesisBlock, chainParams->GenesisBlock().GetHash());

    // target timespan is an even multiple of spacing
    BOOST_CHECK_EQUAL(consensus.nPowTargetTimespan % consensus.nPowTargetSpacing, 0);

    // genesis nBits is positive, doesn't overflow and is lower than powLimit
    arith_uint256 pow_compact;
    bool neg, over;
    pow_compact.SetCompact(chainParams->GenesisBlock().nBits, &neg, &over);
    BOOST_CHECK(!neg);
    BOOST_CHECK(pow_compact != 0);
    BOOST_CHECK(!over);
    BOOST_CHECK(UintToArith256(consensus.powLimit) >= pow_compact);

    // the fork block's difficulty reset happens on a retarget block, so the fork height is one, and its
    // forced difficulty is a valid target within powLimit
    if (consensus.EcashHeight > 0) {
        BOOST_CHECK_EQUAL(consensus.EcashHeight % consensus.DifficultyAdjustmentInterval(consensus.EcashHeight), 0);
        arith_uint256 fork_target;
        fork_target.SetCompact(consensus.EcashForkBits, &neg, &over);
        BOOST_CHECK(!neg && !over && fork_target != 0);
        BOOST_CHECK(fork_target <= UintToArith256(consensus.powLimit));
    }

    // check max target * 4*nPowTargetTimespan doesn't overflow -- see pow.cpp:CalculateNextWorkRequired()
    if (!consensus.fPowNoRetargeting) {
        arith_uint256 targ_max{UintToArith256(uint256{"ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"})};
        targ_max /= consensus.nPowTargetTimespan*4;
        BOOST_CHECK(UintToArith256(consensus.powLimit) < targ_max);
    }
}

BOOST_AUTO_TEST_CASE(ChainParams_MAIN_sanity)
{
    sanity_check_chainparams(*m_node.args, ChainType::MAIN);
}

BOOST_AUTO_TEST_CASE(ChainParams_REGTEST_sanity)
{
    sanity_check_chainparams(*m_node.args, ChainType::REGTEST);
}

BOOST_AUTO_TEST_CASE(ChainParams_TESTNET_sanity)
{
    sanity_check_chainparams(*m_node.args, ChainType::TESTNET);
}

BOOST_AUTO_TEST_CASE(ChainParams_TESTNET4_sanity)
{
    sanity_check_chainparams(*m_node.args, ChainType::TESTNET4);
}

BOOST_AUTO_TEST_CASE(ChainParams_EASYNET_sanity)
{
    sanity_check_chainparams(*m_node.args, ChainType::EASYNET);
    const auto consensus = CreateChainParams(*m_node.args, ChainType::EASYNET)->GetConsensus();
    // easynet-4: eCash mainnet's 288-block rule from block 288, with the fork block at difficulty 1.4255, and no
    // 20-minute rule; easynet-4.2: eCash's ASERT from block 6,624; easynet-4.3: eCash's 4,032-block coinbase maturity
    // for coinbases from block 6,912 (one 288-block window after ASERT)
    BOOST_CHECK(!consensus.fPowAllowMinDifficultyBlocks);
    BOOST_CHECK_EQUAL(consensus.EcashHeight, 288);
    BOOST_CHECK_EQUAL(consensus.EcashForkBits, 0x1d00b395U);
    BOOST_CHECK(consensus.ecash_asert_height == 6624);
    BOOST_CHECK(consensus.ecash_coinbase_maturity_height == 6912);
    BOOST_CHECK_EQUAL(consensus.CoinbaseMaturity(6911), COINBASE_MATURITY);
    BOOST_CHECK_EQUAL(consensus.CoinbaseMaturity(6912), ECASH_COINBASE_MATURITY);
    BOOST_CHECK_EQUAL(ECASH_COINBASE_MATURITY, 4032);
}

// easynet-4.2: eCash's ASERT (PR #6) from block 6,624, a 288-block boundary as mainnet's 987,840 is. Below it the
// 288-block rule, unchanged; from it, aserti3-2d from the anchor, block 6,623, and the anchor's parent's time. The
// expected bits come from an independent aserti3-2d in Python (the BCH spec, full precision) with easynet's powLimit.
BOOST_AUTO_TEST_CASE(easynet_asert_handover)
{
    const auto chainParams = CreateChainParams(*m_node.args, ChainType::EASYNET);
    const auto& params = chainParams->GetConsensus();
    BOOST_REQUIRE(params.ecash_asert_height);
    const int h{*params.ecash_asert_height};
    BOOST_CHECK_EQUAL(h % params.DifficultyAdjustmentInterval(h), 0);
    BOOST_CHECK(!params.EcashAsertActive(h - 1));
    BOOST_CHECK(params.EcashAsertActive(h));

    // An on-schedule chain to h + 200, every block from the fork on at the fork bits; the anchor carries them too.
    const int64_t spacing{params.nPowTargetSpacing};
    const int64_t half_life{2 * 24 * 60 * 60};
    const uint32_t anchor_bits{params.EcashForkBits};
    const int64_t t0{chainParams->GenesisBlock().nTime};
    std::vector<CBlockIndex> blocks(h + 201);
    for (int i = 0; i < (int)blocks.size(); i++) {
        blocks[i].pprev = i ? &blocks[i - 1] : nullptr;
        blocks[i].nHeight = i;
        blocks[i].nTime = t0 + i * spacing;
        blocks[i].nBits = i < params.EcashHeight ? chainParams->GenesisBlock().nBits : anchor_bits;
        blocks[i].BuildSkip();
    }
    const auto next = [&](int height, int64_t delay) {
        CBlockHeader header;
        header.nTime = blocks[height - 1].nTime + delay;
        return GetNextWorkRequired(&blocks[height - 1], &header, params);
    };
    // Move every block from `from` on by `secs` (negative: earlier), and back.
    const auto shift = [&](int from, int64_t secs) {
        for (int i = from; i < (int)blocks.size(); i++) blocks[i].nTime += secs;
    };

    // The anchor itself is the 288-block rule's: its parent's bits, however late it is.
    BOOST_CHECK_EQUAL(next(h - 1, 2 * 60 * 60), anchor_bits);
    BOOST_CHECK(PermittedDifficultyTransition(params, h - 1, anchor_bits, anchor_bits));
    // From h the header check needs the branch's anchor, so the quick transition check refuses.
    BOOST_CHECK(!PermittedDifficultyTransition(params, h, anchor_bits, anchor_bits));

    // On schedule the target stays the anchor's, whatever the new block's own time.
    BOOST_CHECK_EQUAL(next(h, spacing), anchor_bits);
    BOOST_CHECK_EQUAL(next(h, 2 * 60 * 60), anchor_bits);
    BOOST_CHECK_EQUAL(next(h + 200, spacing), anchor_bits);

    // The first block measures the anchor's own interval: an anchor 1 h after its parent eases the target.
    shift(h - 1, 3600 - spacing);
    BOOST_CHECK_EQUAL(next(h, spacing), 0x1d00b5c2U);
    shift(h - 1, spacing - 3600);

    // Later blocks measure from the anchor's parent: a half-life late doubles the target; a day early, or three
    // days late, as aserti3-2d says; 300 half-lives either way meets powLimit or the smallest target.
    for (const auto& [secs, bits] : std::vector<std::pair<int64_t, uint32_t>>{
             {half_life, 0x1d01672aU},
             {-24 * 60 * 60, 0x1c7ef90cU},
             {3 * 24 * 60 * 60, 0x1d01fbe4U},
             {300 * half_life, 0x1e00ffffU},
             {-300 * half_life, 0x01010000U},
         }) {
        shift(h, secs);
        BOOST_CHECK_EQUAL(next(h + 200, spacing), bits);
        shift(h, -secs);
    }
    BOOST_CHECK_EQUAL(UintToArith256(params.powLimit).GetCompact(), 0x1e00ffffU);
}

// easynet-4: eCash mainnet's 288-block rule from EcashHeight. Before it, the genesis difficulty, with no 20-minute
// rule; at it, the forced fork difficulty, whatever the chain before looked like; then that difficulty, with no
// 20-minute rule, up to the first retarget, which measures from the fork block; each retarget after that starts at
// the previous window's last block. Each step is (6 * old + measured) / 7, measured clamped to a quarter and four times the 288 * 600 s
// target, so difficulty moves at most +12% or -30% a window.
BOOST_AUTO_TEST_CASE(easynet_288_block_rule)
{
    const auto chainParams = CreateChainParams(*m_node.args, ChainType::EASYNET);
    const auto& params = chainParams->GetConsensus();
    const int fork = params.EcashHeight;
    const int64_t spacing = params.nPowTargetSpacing;
    const int64_t window = 288 * spacing;
    const arith_uint256 pow_limit{UintToArith256(params.powLimit)};
    const uint32_t pow_limit_bits = pow_limit.GetCompact();
    const uint32_t normal_bits = chainParams->GenesisBlock().nBits;
    const int64_t t0 = chainParams->GenesisBlock().nTime;
    BOOST_REQUIRE_EQUAL(params.DifficultyAdjustmentInterval(fork - 1), 2016);
    BOOST_REQUIRE_EQUAL(params.DifficultyAdjustmentInterval(fork), 288);

    // An on-schedule chain: the genesis bits up to the fork, which then carries the fork bits.
    std::vector<CBlockIndex> blocks(fork + 3 * 288 + 1);
    for (int i = 0; i < (int)blocks.size(); i++) {
        blocks[i].pprev = i ? &blocks[i - 1] : nullptr;
        blocks[i].nHeight = i;
        blocks[i].nTime = t0 + i * spacing;
        blocks[i].nBits = i < fork ? normal_bits : params.EcashForkBits;
    }
    const auto next = [&](int height, int64_t delay) {
        CBlockHeader header;
        header.nTime = blocks[height - 1].nTime + delay;
        return GetNextWorkRequired(&blocks[height - 1], &header, params);
    };
    const auto damped = [&](uint32_t old_bits, int64_t measured) {
        measured = std::clamp(measured, window / 4, window * 4);
        arith_uint256 target;
        target.SetCompact(old_bits);
        target *= 6 * window + measured;
        target /= 7 * window;
        return std::min(target, pow_limit).GetCompact();
    };

    // Before the fork the genesis bits hold, however late the block: no ASERT, no 20-minute rule.
    for (const int height : {1, 2, fork - 1}) {
        BOOST_CHECK_EQUAL(next(height, spacing), normal_bits);
        BOOST_CHECK_EQUAL(next(height, 2 * spacing + 1), normal_bits);
        BOOST_CHECK_EQUAL(next(height, 2 * 60 * 60), normal_bits);
    }

    // The fork block: the fork bits, on time or hours late, and whatever the blocks before it took.
    BOOST_CHECK_EQUAL(next(fork, spacing), params.EcashForkBits);
    BOOST_CHECK_EQUAL(next(fork, 3 * 60 * 60), params.EcashForkBits);
    blocks[fork - 288].nTime -= 10 * window;
    BOOST_CHECK_EQUAL(next(fork, spacing), params.EcashForkBits);
    blocks[fork - 288].nTime += 10 * window;

    // Between retargets the parent's bits hold: no 20-minute rule, however late the block.
    for (const int height : {fork + 1, fork + 2, fork + 287}) {
        BOOST_CHECK_EQUAL(next(height, spacing), params.EcashForkBits);
        BOOST_CHECK_EQUAL(next(height, 2 * spacing + 1), params.EcashForkBits);
        BOOST_CHECK_EQUAL(next(height, 2 * 60 * 60), params.EcashForkBits);
        BOOST_CHECK(next(height, 2 * 60 * 60) != pow_limit_bits);
    }

    // The first retarget measures from the fork block itself (287 intervals), not from before the fork.
    const int r1 = fork + 288;
    BOOST_CHECK_EQUAL(next(r1, spacing), damped(params.EcashForkBits, 287 * spacing));
    // A window four times too slow or more is clamped: the target rises by 10/7 (difficulty -30%).
    blocks[fork].nTime -= 10 * window;
    BOOST_CHECK_EQUAL(next(r1, spacing), damped(params.EcashForkBits, window * 4));
    arith_uint256 slow, fork_target;
    slow.SetCompact(next(r1, spacing));
    fork_target.SetCompact(params.EcashForkBits);
    BOOST_CHECK(slow > fork_target * 14 / 10 && slow < fork_target * 15 / 10);
    // A window four times too fast or more is clamped: the target falls by 6.25/7 (difficulty +12%).
    blocks[fork].nTime = blocks[r1 - 1].nTime - 1;
    BOOST_CHECK_EQUAL(next(r1, spacing), damped(params.EcashForkBits, window / 4));
    arith_uint256 fast;
    fast.SetCompact(next(r1, spacing));
    BOOST_CHECK(fast < fork_target * 90 / 100 && fast > fork_target * 89 / 100);
    blocks[fork].nTime = t0 + fork * spacing;

    // The second retarget starts at the first window's last block: exactly 288 intervals on time leaves the
    // target as it was.
    const int r2 = fork + 2 * 288;
    BOOST_CHECK_EQUAL(next(r2, spacing), damped(params.EcashForkBits, window));
    BOOST_CHECK_EQUAL(next(r2, spacing), params.EcashForkBits);
    // Twice as slow: the target rises by 8/7.
    for (int i = r1 - 1; i < r2; i++) blocks[i].nTime = blocks[r1 - 1].nTime + (i - (r1 - 1)) * 2 * spacing;
    BOOST_CHECK_EQUAL(next(r2, spacing), damped(params.EcashForkBits, 2 * window));
}

BOOST_AUTO_TEST_CASE(ChainParams_SIGNET_sanity)
{
    sanity_check_chainparams(*m_node.args, ChainType::SIGNET);
}

BOOST_AUTO_TEST_SUITE_END()
