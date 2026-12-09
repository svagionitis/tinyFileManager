/// @file PerceptualHash.cpp
/// @brief Implementation of zero-heap C++17 video pHash/dHash and audio sub-band fingerprinting.
#include "PerceptualHash.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

#include <array>
#include <vector>

namespace tfm::media {

namespace {

constexpr double kPi{3.14159265358979323846};
constexpr std::size_t kDctSize{32U};
constexpr std::size_t kDctLowFreq{8U};
constexpr std::size_t kAudioFftLog2{11U};
constexpr std::int16_t kSilenceThreshold{128};

[[nodiscard]] bool isDurationCompat(std::uint64_t durA,
                                    std::uint64_t durB,
                                    float minRatio,
                                    std::uint64_t maxDiffMs) noexcept {
    if ((durA == 0U) || (durB == 0U)) {
        return true;
    }
    const std::uint64_t hi{(durA >= durB) ? durA : durB};
    const std::uint64_t lo{(durA >= durB) ? durB : durA};
    const std::uint64_t diff{hi - lo};
    if (diff > maxDiffMs) {
        return false;
    }
    const float ratio{static_cast<float>(lo) / static_cast<float>(hi)};
    return ratio >= minRatio;
}

void sortFloats63(std::array<float, 63U>& vals) noexcept {
    for (std::size_t i{1U}; i < vals.size(); ++i) {
        const float key{vals[i]};
        std::size_t j{i};
        while ((j > 0U) && (vals[j - 1U] > key)) {
            vals[j] = vals[j - 1U];
            --j;
        }
        vals[j] = key;
    }
}

void fftRadix2(std::array<float, kAudioFftSize>& re,
               std::array<float, kAudioFftSize>& im) noexcept {
    // Bit-reversal permutation for N = 2048 (11 bits).
    for (std::size_t i{0U}; i < kAudioFftSize; ++i) {
        std::size_t rev{0U};
        std::size_t tmp{i};
        for (std::size_t b{0U}; b < kAudioFftLog2; ++b) {
            rev = (rev << 1U) | (tmp & 1U);
            tmp >>= 1U;
        }
        if (rev > i) {
            const float tr{re[i]};
            re[i] = re[rev];
            re[rev] = tr;
            const float ti{im[i]};
            im[i] = im[rev];
            im[rev] = ti;
        }
    }

    // Iterative Cooley-Tukey butterfly stages.
    for (std::size_t len{2U}; len <= kAudioFftSize; len <<= 1U) {
        const std::size_t half{len >> 1U};
        const double angleStep{(-2.0 * kPi) / static_cast<double>(len)};
        const float wStepRe{static_cast<float>(std::cos(angleStep))};
        const float wStepIm{static_cast<float>(std::sin(angleStep))};

        for (std::size_t base{0U}; base < kAudioFftSize; base += len) {
            float wRe{1.0f};
            float wIm{0.0f};
            for (std::size_t j{0U}; j < half; ++j) {
                const std::size_t uIdx{base + j};
                const std::size_t vIdx{uIdx + half};
                const float tRe{(wRe * re[vIdx]) - (wIm * im[vIdx])};
                const float tIm{(wRe * im[vIdx]) + (wIm * re[vIdx])};

                re[vIdx] = re[uIdx] - tRe;
                im[vIdx] = im[uIdx] - tIm;
                re[uIdx] += tRe;
                im[uIdx] += tIm;

                const float nextWRe{(wRe * wStepRe) - (wIm * wStepIm)};
                const float nextWIm{(wRe * wStepIm) + (wIm * wStepRe)};
                wRe = nextWRe;
                wIm = nextWIm;
            }
        }
    }
}

void initBandEdges(std::array<std::size_t, kAudioBandCount + 1U>& edges) noexcept {
    // 33 logarithmically spaced frequency bands across 300 Hz .. 2000 Hz.
    constexpr double kLowHz{300.0};
    constexpr double kHighHz{2000.0};
    const double ratio{kHighHz / kLowHz};
    const double binScale{static_cast<double>(kAudioFftSize) /
                          static_cast<double>(kAudioSampleRateHz)};

    for (std::size_t m{0U}; m <= kAudioBandCount; ++m) {
        const double frac{static_cast<double>(m) / static_cast<double>(kAudioBandCount)};
        const double freq{kLowHz * std::pow(ratio, frac)};
        std::size_t bin{static_cast<std::size_t>(std::lround(freq * binScale))};
        if (bin >= (kAudioFftSize / 2U)) {
            bin = (kAudioFftSize / 2U) - 1U;
        }
        edges[m] = bin;
    }
    for (std::size_t m{1U}; m <= kAudioBandCount; ++m) {
        if (edges[m] <= edges[m - 1U]) {
            edges[m] = edges[m - 1U] + 1U;
        }
    }
}

void computeBandEnergies(const std::array<float, kAudioFftSize>& re,
                         const std::array<float, kAudioFftSize>& im,
                         const std::array<std::size_t, kAudioBandCount + 1U>& edges,
                         std::array<float, kAudioBandCount>& outEnergy) noexcept {
    constexpr float kNormFloor{1.0e-4f};
    float total{0.0f};
    for (std::size_t m{0U}; m < kAudioBandCount; ++m) {
        float sum{0.0f};
        const std::size_t bStart{edges[m]};
        const std::size_t bEnd{edges[m + 1U]};
        for (std::size_t k{bStart}; k < bEnd; ++k) {
            sum += (re[k] * re[k]) + (im[k] * im[k]);
        }
        outEnergy[m] = sum;
        total += sum;
    }

    const float invTotal{(total > 1.0e-12f) ? (1.0f / total) : 0.0f};
    for (std::size_t m{0U}; m < kAudioBandCount; ++m) {
        outEnergy[m] = std::log((outEnergy[m] * invTotal) + kNormFloor);
    }
}

void storeBe32(std::uint8_t* dst, std::uint32_t val) noexcept {
    dst[0] = static_cast<std::uint8_t>((val >> 24U) & 0xFFU);
    dst[1] = static_cast<std::uint8_t>((val >> 16U) & 0xFFU);
    dst[2] = static_cast<std::uint8_t>((val >> 8U) & 0xFFU);
    dst[3] = static_cast<std::uint8_t>(val & 0xFFU);
}

[[nodiscard]] std::uint32_t loadBe32(const std::uint8_t* src) noexcept {
    return (static_cast<std::uint32_t>(src[0]) << 24U) |
           (static_cast<std::uint32_t>(src[1]) << 16U) |
           (static_cast<std::uint32_t>(src[2]) << 8U) |
           static_cast<std::uint32_t>(src[3]);
}

void storeBe64(std::uint8_t* dst, std::uint64_t val) noexcept {
    for (std::size_t i{0U}; i < 8U; ++i) {
        const std::uint32_t shift{static_cast<std::uint32_t>((7U - i) * 8U)};
        dst[i] = static_cast<std::uint8_t>((val >> shift) & 0xFFU);
    }
}

[[nodiscard]] std::uint64_t loadBe64(const std::uint8_t* src) noexcept {
    std::uint64_t out{0U};
    for (std::size_t i{0U}; i < 8U; ++i) {
        out = (out << 8U) | static_cast<std::uint64_t>(src[i]);
    }
    return out;
}

} // namespace

std::uint32_t popcount32(std::uint32_t bits) noexcept {
    bits = bits - ((bits >> 1U) & 0x55555555U);
    bits = (bits & 0x33333333U) + ((bits >> 2U) & 0x33333333U);
    bits = (bits + (bits >> 4U)) & 0x0F0F0F0FU;
    return (bits * 0x01010101U) >> 24U;
}

std::uint32_t popcount64(std::uint64_t bits) noexcept {
    const std::uint32_t lo{static_cast<std::uint32_t>(bits & 0xFFFFFFFFULL)};
    const std::uint32_t hi{static_cast<std::uint32_t>(bits >> 32U)};
    return popcount32(lo) + popcount32(hi);
}

std::uint32_t hamming32(std::uint32_t a, std::uint32_t b) noexcept {
    return popcount32(a ^ b);
}

std::uint32_t hamming64(std::uint64_t a, std::uint64_t b) noexcept {
    return popcount64(a ^ b);
}

bool resizeGray32x32(const std::uint8_t* src,
                     std::uint32_t srcW,
                     std::uint32_t srcH,
                     std::array<std::uint8_t, kVideoHashPixels>& outGray) noexcept {
    if ((src == nullptr) || (srcW == 0U) || (srcH == 0U)) {
        return false;
    }

    const float scaleX{static_cast<float>(srcW) / static_cast<float>(kVideoHashWidth)};
    const float scaleY{static_cast<float>(srcH) / static_cast<float>(kVideoHashHeight)};

    for (std::uint32_t dy{0U}; dy < kVideoHashHeight; ++dy) {
        const float fy{((static_cast<float>(dy) + 0.5f) * scaleY) - 0.5f};
        const float clampedY{(fy < 0.0f) ? 0.0f : fy};
        const std::uint32_t y0{static_cast<std::uint32_t>(clampedY)};
        const std::uint32_t y1{(y0 + 1U < srcH) ? (y0 + 1U) : (srcH - 1U)};
        const float wy{clampedY - static_cast<float>(y0)};

        for (std::uint32_t dx{0U}; dx < kVideoHashWidth; ++dx) {
            const float fx{((static_cast<float>(dx) + 0.5f) * scaleX) - 0.5f};
            const float clampedX{(fx < 0.0f) ? 0.0f : fx};
            const std::uint32_t x0{static_cast<std::uint32_t>(clampedX)};
            const std::uint32_t x1{(x0 + 1U < srcW) ? (x0 + 1U) : (srcW - 1U)};
            const float wx{clampedX - static_cast<float>(x0)};

            const std::size_t row0{static_cast<std::size_t>(y0) * static_cast<std::size_t>(srcW)};
            const std::size_t row1{static_cast<std::size_t>(y1) * static_cast<std::size_t>(srcW)};
            const float p00{static_cast<float>(src[row0 + x0])};
            const float p10{static_cast<float>(src[row0 + x1])};
            const float p01{static_cast<float>(src[row1 + x0])};
            const float p11{static_cast<float>(src[row1 + x1])};

            const float top{p00 + (wx * (p10 - p00))};
            const float bot{p01 + (wx * (p11 - p01))};
            const float val{top + (wy * (bot - top))};
            const float rounded{val + 0.5f};
            const std::uint8_t clamped{
                (rounded <= 0.0f) ? static_cast<std::uint8_t>(0U)
                                  : ((rounded >= 255.0f) ? static_cast<std::uint8_t>(255U)
                                                         : static_cast<std::uint8_t>(rounded))};
            outGray[(static_cast<std::size_t>(dy) * kVideoHashWidth) + dx] = clamped;
        }
    }
    return true;
}

std::uint64_t computeVideoPhash(
    const std::array<std::uint8_t, kVideoHashPixels>& gray32x32) noexcept {
    // Precompute 8x32 cosine basis for top-left 8x8 Type-II 2D DCT.
    std::array<std::array<float, kDctSize>, kDctLowFreq> cosTable{};
    for (std::size_t u{0U}; u < kDctLowFreq; ++u) {
        for (std::size_t x{0U}; x < kDctSize; ++x) {
            const double angle{
                (kPi * static_cast<double>((2U * x) + 1U) * static_cast<double>(u)) /
                static_cast<double>(2U * kDctSize)};
            cosTable[u][x] = static_cast<float>(std::cos(angle));
        }
    }

    // Horizontal 1D DCT pass: 32 rows -> 32x8 intermediate block.
    std::array<std::array<float, kDctLowFreq>, kDctSize> horiz{};
    for (std::size_t y{0U}; y < kDctSize; ++y) {
        const std::size_t rowOff{y * kDctSize};
        for (std::size_t u{0U}; u < kDctLowFreq; ++u) {
            float sum{0.0f};
            for (std::size_t x{0U}; x < kDctSize; ++x) {
                sum += static_cast<float>(gray32x32[rowOff + x]) * cosTable[u][x];
            }
            horiz[y][u] = sum;
        }
    }

    // Vertical 1D DCT pass: 32x8 -> 8x8 low-frequency coefficients.
    std::array<float, 64U> dct{};
    for (std::size_t v{0U}; v < kDctLowFreq; ++v) {
        for (std::size_t u{0U}; u < kDctLowFreq; ++u) {
            float sum{0.0f};
            for (std::size_t y{0U}; y < kDctSize; ++y) {
                sum += horiz[y][u] * cosTable[v][y];
            }
            dct[(v * kDctLowFreq) + u] = sum;
        }
    }

    // Median of the 63 AC coefficients (excluding DC term dct[0]).
    std::array<float, 63U> ac{};
    for (std::size_t i{0U}; i < 63U; ++i) {
        ac[i] = dct[i + 1U];
    }
    sortFloats63(ac);
    const float median{ac[31U]};

    std::uint64_t hash{0U};
    for (std::size_t i{1U}; i < 64U; ++i) {
        if (dct[i] > median) {
            hash |= (std::uint64_t{1U} << i);
        }
    }
    return hash;
}

std::uint64_t computeVideoDhash(
    const std::array<std::uint8_t, kVideoHashPixels>& gray32x32) noexcept {
    // Downsample 32x32 -> 9x8 average grid on stack and compare adjacent columns.
    constexpr std::size_t kW{9U};
    constexpr std::size_t kH{8U};
    std::array<float, kW * kH> grid{};

    for (std::size_t gy{0U}; gy < kH; ++gy) {
        const std::size_t y0{gy * 4U};
        const std::size_t y1{y0 + 4U};
        for (std::size_t gx{0U}; gx < kW; ++gx) {
            const std::size_t x0{(gx * kVideoHashWidth) / kW};
            std::size_t x1{((gx + 1U) * kVideoHashWidth) / kW};
            if (x1 <= x0) {
                x1 = x0 + 1U;
            }
            std::uint32_t sum{0U};
            std::uint32_t cnt{0U};
            for (std::size_t y{y0}; y < y1; ++y) {
                const std::size_t rowOff{y * kVideoHashWidth};
                for (std::size_t x{x0}; x < x1; ++x) {
                    sum += static_cast<std::uint32_t>(gray32x32[rowOff + x]);
                    ++cnt;
                }
            }
            grid[(gy * kW) + gx] =
                (cnt > 0U) ? (static_cast<float>(sum) / static_cast<float>(cnt)) : 0.0f;
        }
    }

    std::uint64_t hash{0U};
    std::uint32_t bitIdx{0U};
    for (std::size_t gy{0U}; gy < kH; ++gy) {
        const std::size_t rowOff{gy * kW};
        for (std::size_t gx{0U}; gx < 8U; ++gx) {
            if (grid[rowOff + gx] > grid[rowOff + gx + 1U]) {
                hash |= (std::uint64_t{1U} << bitIdx);
            }
            ++bitIdx;
        }
    }
    return hash;
}

VideoFpMatchResult compareVideoFp(const std::uint64_t* hashesA,
                                  std::size_t countA,
                                  std::uint64_t durationMsA,
                                  const std::uint64_t* hashesB,
                                  std::size_t countB,
                                  std::uint64_t durationMsB,
                                  const VideoFpCompareOpts& opts) noexcept {
    VideoFpMatchResult best{};
    if ((hashesA == nullptr) || (hashesB == nullptr) || (countA == 0U) || (countB == 0U)) {
        return best;
    }

    best.durationCompatible = isDurationCompat(
        durationMsA, durationMsB, opts.minDurationRatio, opts.maxDurationDiffMs);
    if (!best.durationCompatible) {
        return best;
    }

    const std::int32_t maxShift{static_cast<std::int32_t>(opts.maxTemporalShift)};
    for (std::int32_t shift{-maxShift}; shift <= maxShift; ++shift) {
        std::uint32_t matched{0U};
        std::uint32_t compared{0U};

        for (std::size_t idxA{0U}; idxA < countA; ++idxA) {
            const std::int64_t signedB{static_cast<std::int64_t>(idxA) + static_cast<std::int64_t>(shift)};
            if ((signedB < 0) || (static_cast<std::size_t>(signedB) >= countB)) {
                continue;
            }
            const std::size_t idxB{static_cast<std::size_t>(signedB)};
            ++compared;
            if (hamming64(hashesA[idxA], hashesB[idxB]) <= opts.maxFrameHamming) {
                ++matched;
            }
        }

        if (compared == 0U) {
            continue;
        }
        const float sim{static_cast<float>(matched) / static_cast<float>(compared)};
        if ((sim > best.similarity) || ((sim == best.similarity) && (matched > best.matchedFrames))) {
            best.similarity = sim;
            best.matchedFrames = matched;
            best.comparedFrames = compared;
            best.bestShift = shift;
        }
    }

    return best;
}

std::size_t computeAudioFp(const std::int16_t* pcmMono11k,
                           std::size_t sampleCount,
                           std::uint32_t* outSubHashes,
                           std::size_t maxOutFrames) noexcept {
    if ((pcmMono11k == nullptr) || (outSubHashes == nullptr) || (maxOutFrames == 0U)) {
        return 0U;
    }

    // Skip leading digital silence so trimmed/padded encodes align cleanly.
    std::size_t startSample{0U};
    while (startSample < sampleCount) {
        const std::int32_t sample{static_cast<std::int32_t>(pcmMono11k[startSample])};
        const std::int32_t mag{(sample < 0) ? -sample : sample};
        if (mag >= static_cast<std::int32_t>(kSilenceThreshold)) {
            break;
        }
        ++startSample;
    }

    if ((sampleCount <= startSample) || ((sampleCount - startSample) < (kAudioFftSize + kAudioHopSize))) {
        return 0U;
    }

    const std::size_t frameCap{(maxOutFrames < kMaxAudioFpFrames) ? maxOutFrames : kMaxAudioFpFrames};

    std::array<float, kAudioFftSize> hann{};
    for (std::size_t n{0U}; n < kAudioFftSize; ++n) {
        const double phase{(2.0 * kPi * static_cast<double>(n)) /
                           static_cast<double>(kAudioFftSize - 1U)};
        hann[n] = static_cast<float>(0.5 * (1.0 - std::cos(phase)));
    }

    std::array<std::size_t, kAudioBandCount + 1U> edges{};
    initBandEdges(edges);

    std::array<float, kAudioFftSize> re{};
    std::array<float, kAudioFftSize> im{};
    std::array<float, kAudioBandCount> prevEnergy{};
    std::array<float, kAudioBandCount> currEnergy{};

    bool hasPrev{false};
    std::size_t written{0U};
    std::size_t pos{startSample};

    while ((pos + kAudioFftSize <= sampleCount) && (written < frameCap)) {
        for (std::size_t n{0U}; n < kAudioFftSize; ++n) {
            re[n] = (static_cast<float>(pcmMono11k[pos + n]) / 32768.0f) * hann[n];
            im[n] = 0.0f;
        }

        fftRadix2(re, im);
        computeBandEnergies(re, im, edges, currEnergy);

        if (hasPrev) {
            std::uint32_t word{0U};
            for (std::size_t m{0U}; m < 32U; ++m) {
                const float currDiff{currEnergy[m] - currEnergy[m + 1U]};
                const float prevDiff{prevEnergy[m] - prevEnergy[m + 1U]};
                if ((currDiff - prevDiff) > 0.0f) {
                    word |= (std::uint32_t{1U} << static_cast<std::uint32_t>(m));
                }
            }
            outSubHashes[written] = word;
            ++written;
        } else {
            hasPrev = true;
        }

        prevEnergy = currEnergy;
        pos += kAudioHopSize;
    }

    return written;
}

AudioFpMatchResult compareAudioFp(const std::uint32_t* fpA,
                                  std::size_t countA,
                                  std::uint64_t durationMsA,
                                  const std::uint32_t* fpB,
                                  std::size_t countB,
                                  std::uint64_t durationMsB,
                                  const AudioFpCompareOpts& opts) noexcept {
    AudioFpMatchResult best{};
    if ((fpA == nullptr) || (fpB == nullptr) || (countA == 0U) || (countB == 0U)) {
        return best;
    }

    best.durationCompatible = isDurationCompat(
        durationMsA, durationMsB, opts.minDurationRatio, opts.maxDurationDiffMs);
    if (!best.durationCompatible) {
        return best;
    }

    const std::size_t minOverlap{(opts.minOverlapFrames > 0U) ? opts.minOverlapFrames : 1U};
    const std::int32_t maxShift{static_cast<std::int32_t>(opts.maxShiftFrames)};

    for (std::int32_t shift{-maxShift}; shift <= maxShift; ++shift) {
        const std::size_t startA{(shift < 0) ? static_cast<std::size_t>(-shift) : 0U};
        const std::size_t startB{(shift > 0) ? static_cast<std::size_t>(shift) : 0U};
        if ((startA >= countA) || (startB >= countB)) {
            continue;
        }

        const std::size_t remA{countA - startA};
        const std::size_t remB{countB - startB};
        const std::size_t overlap{(remA < remB) ? remA : remB};
        if (overlap < minOverlap) {
            continue;
        }

        std::uint64_t totalXorBits{0U};
        for (std::size_t i{0U}; i < overlap; ++i) {
            totalXorBits += static_cast<std::uint64_t>(hamming32(fpA[startA + i], fpB[startB + i]));
        }

        const std::uint64_t totalBits{static_cast<std::uint64_t>(overlap) * 32U};
        const float ber{static_cast<float>(totalXorBits) / static_cast<float>(totalBits)};
        if (ber < best.bestBer) {
            best.bestBer = ber;
            best.bestShiftFrames = shift;
            best.overlapFrames = overlap;
        }
    }

    if (best.overlapFrames > 0U) {
        const float rawSim{1.0f - (best.bestBer / 0.50f)};
        best.similarity = (rawSim < 0.0f) ? 0.0f : ((rawSim > 1.0f) ? 1.0f : rawSim);
    }
    return best;
}

void serializeVideoFp(const std::vector<std::uint64_t>& hashes,
                      std::vector<std::uint8_t>& outBlob) {
    outBlob.clear();
    const std::size_t count{(hashes.size() < kMaxVideoFpFrames) ? hashes.size() : kMaxVideoFpFrames};
    outBlob.resize(count * 8U);
    for (std::size_t i{0U}; i < count; ++i) {
        storeBe64(outBlob.data() + (i * 8U), hashes[i]);
    }
}

bool deserializeVideoFp(const std::uint8_t* data,
                        std::size_t len,
                        std::vector<std::uint64_t>& outHashes) {
    outHashes.clear();
    if (len == 0U) {
        return true;
    }
    if ((data == nullptr) || ((len % 8U) != 0U) || (len > (kMaxVideoFpFrames * 8U))) {
        return false;
    }
    const std::size_t count{len / 8U};
    outHashes.resize(count);
    for (std::size_t i{0U}; i < count; ++i) {
        outHashes[i] = loadBe64(data + (i * 8U));
    }
    return true;
}

void serializeAudioFp(const std::vector<std::uint32_t>& subHashes,
                      std::vector<std::uint8_t>& outBlob) {
    outBlob.clear();
    const std::size_t count{
        (subHashes.size() < kMaxAudioFpFrames) ? subHashes.size() : kMaxAudioFpFrames};
    outBlob.resize(count * 4U);
    for (std::size_t i{0U}; i < count; ++i) {
        storeBe32(outBlob.data() + (i * 4U), subHashes[i]);
    }
}

bool deserializeAudioFp(const std::uint8_t* data,
                        std::size_t len,
                        std::vector<std::uint32_t>& outSubHashes) {
    outSubHashes.clear();
    if (len == 0U) {
        return true;
    }
    if ((data == nullptr) || ((len % 4U) != 0U) || (len > (kMaxAudioFpFrames * 4U))) {
        return false;
    }
    const std::size_t count{len / 4U};
    outSubHashes.resize(count);
    for (std::size_t i{0U}; i < count; ++i) {
        outSubHashes[i] = loadBe32(data + (i * 4U));
    }
    return true;
}

} // namespace tfm::media
