#include <QtTest>
#include <array>
#include <atomic>
#include <limits>
#include <thread>
#include <stdexcept>

#include "measurement/capture/sampleblockqueue.h"

using namespace soundlevel;

class SampleBlockQueueTest : public QObject
{
    Q_OBJECT

private slots:
    void copiesInterleavedSamplesAndNativeTiming()
    {
        SampleBlockQueue queue(2, 4, 2);
        SampleTiming timing;
        timing.devicePosition = 123;
        timing.monotonicStartNs = 456;
        timing.utcStartMs = 789;
        timing.flags = SampleTiming::DevicePositionValid | SampleTiming::MonotonicTimeValid |
                       SampleTiming::UtcTimeValid | SampleTiming::DeviceDiscontinuity;
        std::array<float, 8> input{1, 2, 3, 4, 5, 6, 7, 8};
        QCOMPARE(queue.push(input.data(), 4, timing), SampleBlockQueue::PushResult::Accepted);
        input.fill(0);
        SampleBlock block;
        QVERIFY(queue.tryPop(block));
        QCOMPARE(block.firstFrame, 0);
        QCOMPARE(block.frameCount, 4);
        QCOMPARE(block.channelCount, 2);
        QCOMPARE(block.interleaved, (std::vector<float>{1, 2, 3, 4, 5, 6, 7, 8}));
        QCOMPARE(block.timing.devicePosition, 123);
        QCOMPARE(block.timing.monotonicStartNs, 456);
        QCOMPARE(block.timing.utcStartMs, 789);
        QCOMPARE(block.timing.flags, timing.flags);
        QVERIFY(!queue.tryPop(block));
        QCOMPARE(queue.statistics().nextFrame, 4);
        QCOMPARE(queue.statistics().droppedFrames, 0);
    }

    void overflowRejectsInsteadOfOverwritingAndPreservesGap()
    {
        SampleBlockQueue queue(1, 2, 2);
        const float samples[]{0.25f, 0.5f};
        QCOMPARE(queue.push(samples, 2, {}), SampleBlockQueue::PushResult::Accepted);
        QCOMPARE(queue.push(samples, 2, {}), SampleBlockQueue::PushResult::Accepted);
        QCOMPARE(queue.push(samples, 2, {}), SampleBlockQueue::PushResult::Full);
        QCOMPARE(queue.statistics().droppedFrames, 2);
        QCOMPARE(queue.statistics().rejectedBlocks, 1);
        SampleBlock block;
        QVERIFY(queue.tryPop(block));
        QCOMPARE(block.firstFrame, 0);
        QCOMPARE(queue.push(samples, 2, {}), SampleBlockQueue::PushResult::Accepted);
        QVERIFY(queue.tryPop(block));
        QCOMPARE(block.firstFrame, 2);
        QVERIFY(queue.tryPop(block));
        QCOMPARE(block.firstFrame, 6);
        QVERIFY(block.timing.flags & SampleTiming::InputRejectedBefore);
        QCOMPARE(block.timing.flags & SampleTiming::UtcTimeValid, 0);
        QVERIFY(!queue.tryPop(block));
    }

    void invalidBlocksRetainKnownLostFrameCounts()
    {
        SampleBlockQueue queue(1, 2, 2);
        const float samples[]{0, 0};
        QCOMPARE(queue.push(nullptr, 2, {}), SampleBlockQueue::PushResult::InvalidBlock);
        QCOMPARE(queue.push(samples, 0, {}), SampleBlockQueue::PushResult::InvalidBlock);
        QCOMPARE(queue.push(samples, 3, {}), SampleBlockQueue::PushResult::InvalidBlock);
        QCOMPARE(queue.statistics().nextFrame, 5);
        QCOMPARE(queue.statistics().droppedFrames, 5);
        QCOMPARE(queue.statistics().rejectedBlocks, 3);
        QCOMPARE(queue.push(samples, 2, {}), SampleBlockQueue::PushResult::Accepted);
        SampleBlock block;
        QVERIFY(queue.tryPop(block));
        QCOMPARE(block.firstFrame, 5);
        QVERIFY(block.timing.flags & SampleTiming::InputRejectedBefore);
    }

    void silenceIsRealFramesNotAMissingPacket()
    {
        SampleBlockQueue queue(2, 2, 2);
        QCOMPARE(queue.pushSilence(2, {}), SampleBlockQueue::PushResult::Accepted);
        SampleBlock block;
        QVERIFY(queue.tryPop(block));
        QCOMPARE(block.frameCount, 2);
        QCOMPARE(block.interleaved, (std::vector<float>{0, 0, 0, 0}));
        QCOMPARE(queue.statistics().droppedFrames, 0);
        QCOMPARE(queue.statistics().nextFrame, 2);
    }

    void invalidConfigurationsFailBeforeAllocating()
    {
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, SampleBlockQueue(0, 4, 2));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, SampleBlockQueue(2, 0, 2));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, SampleBlockQueue(2, 4, 1));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, SampleBlockQueue(2, 4, 65537));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, SampleBlockQueue(1024, 1000000, 2));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                SampleBlockQueue(2, std::numeric_limits<std::size_t>::max(), 2));
    }

    void frameCounterCannotWrapIntoValidData()
    {
        if (sizeof(std::size_t) < sizeof(std::uint64_t))
            QSKIP("Counter-boundary fixture requires 64-bit size_t.");
        SampleBlockQueue queue(1, 2, 2);
        const float input[]{0, 0};
        const auto almostMaximum = std::numeric_limits<std::uint64_t>::max() - 1;
        QCOMPARE(queue.push(input, almostMaximum, {}), SampleBlockQueue::PushResult::InvalidBlock);
        QCOMPARE(queue.push(input, 2, {}), SampleBlockQueue::PushResult::CounterOverflow);
        QVERIFY(queue.statistics().counterOverflow);
        QCOMPARE(queue.statistics().droppedFrames, std::numeric_limits<std::uint64_t>::max());
        QCOMPARE(queue.statistics().nextFrame, almostMaximum);
        QCOMPARE(queue.push(input, 1, {}), SampleBlockQueue::PushResult::CounterOverflow);
        SampleBlock block;
        QVERIFY(!queue.tryPop(block));
    }

    void concurrentProducerConsumerPreserveOrderingAndAccountForEveryFrame()
    {
        constexpr std::uint64_t BlockCount = 50000;
        constexpr std::size_t Frames = 8;
        SampleBlockQueue queue(2, Frames, 64);
        std::atomic<bool> done{false};
        std::thread producer([&]() {
            std::array<float, Frames * 2> samples;
            for (std::uint64_t i = 0; i < BlockCount; ++i) {
                samples.fill(static_cast<float>(i));
                SampleTiming timing;
                timing.devicePosition = i * Frames;
                timing.flags = SampleTiming::DevicePositionValid;
                queue.push(samples.data(), Frames, timing);
            }
            done.store(true, std::memory_order_release);
        });
        std::uint64_t captured = 0;
        std::uint64_t previousEnd = 0;
        bool consistent = true;
        SampleBlock block;
        const auto consume = [&]() {
            consistent &= block.firstFrame >= previousEnd;
            consistent &= block.timing.devicePosition == block.firstFrame;
            consistent &= block.frameCount == Frames;
            const auto expected = static_cast<float>(block.firstFrame / Frames);
            for (const auto sample : block.interleaved)
                consistent &= sample == expected;
            if (block.firstFrame > previousEnd)
                consistent &= (block.timing.flags & SampleTiming::InputRejectedBefore) != 0;
            captured += block.frameCount;
            previousEnd = block.firstFrame + block.frameCount;
        };
        for (;;) {
            if (queue.tryPop(block)) {
                consume();
            } else if (done.load(std::memory_order_acquire)) {
                // Acquire the producer's final publication before the final empty check.
                if (!queue.tryPop(block))
                    break;
                consume();
            } else {
                std::this_thread::yield();
            }
        }
        producer.join();
        QVERIFY(consistent);
        const auto statistics = queue.statistics();
        QCOMPARE(statistics.nextFrame, BlockCount * Frames);
        QCOMPARE(captured + statistics.droppedFrames, BlockCount * Frames);
        QCOMPARE(statistics.rejectedBlocks * Frames, statistics.droppedFrames);
        QVERIFY(!statistics.counterOverflow);
    }
};

QTEST_GUILESS_MAIN(SampleBlockQueueTest)
#include "tst_sampleblockqueue.moc"
