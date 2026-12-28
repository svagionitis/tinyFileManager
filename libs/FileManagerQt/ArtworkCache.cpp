/// @file ArtworkCache.cpp
/// @brief Implementation of bounded LRU ArtworkCache with off-thread QImageReader decoding.
#include "ArtworkCache.h"

#include <atomic>
#include <cstddef>

#include <functional>
#include <memory>
#include <string>
#include <utility>

#include <QCoreApplication>
#include <QImageReader>
#include <QMetaObject>
#include <QRunnable>
#include <QThreadPool>

namespace tfm::qt {

namespace {

constexpr int kMaxDecodeDim{4096};

[[nodiscard]] QSize clampDecodeSize(QSize targetSize) noexcept {
    int w{targetSize.width()};
    int h{targetSize.height()};
    if (w < 1) {
        w = 1;
    } else if (w > kMaxDecodeDim) {
        w = kMaxDecodeDim;
    }
    if (h < 1) {
        h = 1;
    } else if (h > kMaxDecodeDim) {
        h = kMaxDecodeDim;
    }
    return QSize{w, h};
}

class DecodeTask final : public QRunnable {
public:
    using DoneFn = std::function<void(const QImage&)>;

    DecodeTask(QString filePath,
               QSize targetSize,
               std::shared_ptr<std::atomic<bool>> alive,
               DoneFn onDone)
        : filePath_{std::move(filePath)},
          targetSize_{targetSize},
          alive_{std::move(alive)},
          onDone_{std::move(onDone)} {
        setAutoDelete(true);
    }

    void run() override {
        if (!alive_->load()) {
            return;
        }
        const QImage decoded{decodeScaledImage(filePath_, targetSize_)};
        QCoreApplication* app{QCoreApplication::instance()};
        if ((app == nullptr) || !alive_->load()) {
            return;
        }
        std::shared_ptr<std::atomic<bool>> aliveCopy{alive_};
        DoneFn doneCopy{std::move(onDone_)};
        QMetaObject::invokeMethod(
            app,
            [aliveCopy, decoded, doneCopy = std::move(doneCopy)]() mutable {
                if (!aliveCopy->load()) {
                    return;
                }
                if (doneCopy) {
                    doneCopy(decoded);
                }
            },
            Qt::QueuedConnection);
    }

private:
    QString filePath_{};
    QSize targetSize_{};
    std::shared_ptr<std::atomic<bool>> alive_{};
    DoneFn onDone_{};
};

} // namespace

QImage decodeScaledImage(const QString& filePath, QSize targetSize) {
    if (filePath.isEmpty()) {
        return QImage{};
    }
    QImageReader reader{filePath};
    reader.setAutoTransform(true);
    if (!reader.canRead()) {
        return QImage{};
    }
    if (targetSize.isValid() && !targetSize.isEmpty()) {
        const QSize clamped{clampDecodeSize(targetSize)};
        const QSize orig{reader.size()};
        if (orig.isValid() && !orig.isEmpty()) {
            reader.setScaledSize(orig.scaled(clamped, Qt::KeepAspectRatio));
        } else {
            reader.setScaledSize(clamped);
        }
    }
    return reader.read();
}

ArtworkCache::ArtworkCache(std::size_t maxEntries) noexcept
    : maxEntries_{(maxEntries == 0U) ? 1U : maxEntries} {}

ArtworkCache::~ArtworkCache() {
    alive_->store(false);
}

void ArtworkCache::put(const std::string& key, const QPixmap& pixmap) {
    const auto it{index_.find(key)};
    if (it != index_.end()) {
        it->second->pixmap = pixmap;
        lru_.splice(lru_.begin(), lru_, it->second);
        return;
    }

    if (lru_.size() >= maxEntries_) {
        const std::string victimKey{lru_.back().key};
        lru_.pop_back();
        index_.erase(victimKey);
    }

    lru_.push_front(Entry{key, pixmap});
    index_[key] = lru_.begin();
}

bool ArtworkCache::get(const std::string& key, QPixmap& outPixmap) {
    const auto it{index_.find(key)};
    if (it == index_.end()) {
        return false;
    }
    lru_.splice(lru_.begin(), lru_, it->second);
    outPixmap = it->second->pixmap;
    return true;
}

bool ArtworkCache::requestFile(const std::string& key,
                               const QString& filePath,
                               QSize targetSize,
                               ArtworkReadyCallback onReady) {
    if (key.empty() || filePath.isEmpty()) {
        return false;
    }
    QPixmap cached{};
    if (get(key, cached)) {
        if (onReady) {
            onReady(key, cached);
        }
        return true;
    }
    if (inFlight_.find(key) != inFlight_.end()) {
        return false;
    }
    inFlight_.insert(key);
    auto onDone = [this, key, cb = std::move(onReady)](const QImage& decoded) {
        inFlight_.erase(key);
        QPixmap pm{};
        if (!decoded.isNull()) {
            pm = QPixmap::fromImage(decoded);
            put(key, pm);
        }
        if (cb) {
            cb(key, pm);
        }
    };
    auto taskOwner{std::make_unique<DecodeTask>(filePath, targetSize, alive_, std::move(onDone))};
    QThreadPool::globalInstance()->start(taskOwner.release());
    return true;
}

void ArtworkCache::clear() noexcept {
    index_.clear();
    lru_.clear();
}

} // namespace tfm::qt
