#include "engine/application/material_texture_reader.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/jobs/job_system.h"

#include <atomic>
#include <fstream>
#include <memory>
#include <unordered_map>
#include <utility>

namespace duct::app {
namespace {

using namespace resource;

constexpr auto kBandBytes = 2ULL * 1024 * 1024;
constexpr auto kBufferedBytes = 16ULL * 1024 * 1024;
constexpr auto kConcurrentReads = 2U;

class FileTextureReader final : public MaterialTextureReader {
  public:
    explicit FileTextureReader(jobs::JobSystem& jobs) : jobs_(jobs) {}

    ~FileTextureReader() override { Stop(); }

    auto Metrics() const noexcept -> IoMetrics override {
        return {buffered_, bytesRead_.load(std::memory_order_relaxed)};
    }

    void Stop() noexcept override {
        stopped_ = true;
        for (auto& [id, read] : files_)
            read->cancel.store(true);
        for (auto& [id, read] : files_) {
            if (!read->work.IsNull())
                Observe(jobs_.Wait(read->work));
        }
        files_.clear();
        buffered_ = 0;
        inFlight_ = 0;
    }

    auto TryOpen(Handle<MaterialTextureSource> generation, std::filesystem::path path)
        -> Result<std::optional<FileId>> override {
        if (stopped_)
            return Result<std::optional<FileId>>::Err(ErrorCode::OperationCancelled,
                                                      "Material texture reader has stopped",
                                                      ErrorSubsystem::Resource);
        Collect();
        if (inFlight_ == kConcurrentReads)
            return Result<std::optional<FileId>>::Ok(std::nullopt);
        auto entry = std::make_shared<File>();
        entry->generation = generation;
        DUCT_TRY_ASSIGN(
            entry->work,
            jobs_.SubmitWorker({
                .body =
                    [this, entry, path = std::move(path)](jobs::JobContext&) {
                        if (entry->cancel.load())
                            return;
                        auto& input = entry->input;
                        // Do not read ahead into mips outside the requested range.
                        input.rdbuf()->pubsetbuf(nullptr, 0);
                        input.open(path, std::ios::binary | std::ios::ate);
                        const auto end = input.tellg();
                        if (end < 0) {
                            entry->error.emplace(ErrorCode::FileNotFound,
                                                 "Cannot open material texture: " + path.string(),
                                                 ErrorSubsystem::Resource);
                            return;
                        }
                        input.seekg(0);
                        auto result = ReadTextureFileLayout(input, static_cast<std::uint64_t>(end));
                        bytesRead_.fetch_add(static_cast<std::uint64_t>(input.gcount()),
                                             std::memory_order_relaxed);
                        if (result.IsOk())
                            entry->layout = std::move(result).Unwrap();
                        else
                            entry->error = std::move(result).TakeError();
                    },
                .debugName = "MaterialTexture.Open",
            }));
        ++inFlight_;
        const auto id = nextFile_++;
        files_.emplace(id, std::move(entry));
        return Result<std::optional<FileId>>::Ok(id);
    }

    auto PollLayout(FileId file) -> Result<const TextureFileLayout*> override {
        Collect();
        const auto& read = *files_.at(file);
        if (!read.work.IsNull())
            return Result<const TextureFileLayout*>::Ok(nullptr);
        return read.error
                   ? Result<const TextureFileLayout*>::Err(Error(*read.error))
                   : Result<const TextureFileLayout*>::Ok(read.layout ? &*read.layout : nullptr);
    }

    auto TryRead(FileId file, MaterialTextureBand band) -> Result<bool> override {
        Collect();
        const auto& entry = files_.at(file);
        if (!entry->work.IsNull() || !entry->bytes.empty() || inFlight_ == kConcurrentReads)
            return Result<bool>::Ok(false);
        if (entry->error)
            return Result<bool>::Err(Error(*entry->error));
        const auto& level = entry->layout->levels.at(band.mip);
        if (band.rowCount == 0 || band.firstRow >= level.blockRows ||
            band.rowCount > level.blockRows - band.firstRow ||
            (band.rowCount > 1 && band.rowCount > kBandBytes / level.tightRowBytes) ||
            level.tightRowBytes > kBufferedBytes) {
            return Result<bool>::Err(ErrorCode::InvalidData, "Material texture band exceeds limits",
                                     ErrorSubsystem::Resource);
        }
        const auto bytes = level.tightRowBytes * band.rowCount;
        if (bytes > kBufferedBytes - buffered_)
            return Result<bool>::Ok(false);
        entry->reserved = bytes;
        buffered_ += bytes;
        auto submitted = jobs_.SubmitWorker({
            .body =
                [this, entry, band, bytes](jobs::JobContext&) {
                    if (entry->cancel.load())
                        return;
                    entry->bytes.resize(static_cast<std::size_t>(bytes));
                    auto result = ReadTextureMipRows(entry->input, *entry->layout, band.mip,
                                                     band.firstRow, band.rowCount, entry->bytes);
                    bytesRead_.fetch_add(static_cast<std::uint64_t>(entry->input.gcount()),
                                         std::memory_order_relaxed);
                    if (result.IsErr())
                        entry->error = std::move(result).TakeError();
                    if (entry->error || entry->cancel.load())
                        std::vector<std::byte>().swap(entry->bytes);
                },
            .debugName = "MaterialTexture.ReadBand",
        });
        if (submitted.IsErr()) {
            buffered_ -= std::exchange(entry->reserved, 0);
            return Result<bool>::Err(std::move(submitted).TakeError());
        }
        entry->work = submitted.Unwrap();
        ++inFlight_;
        return Result<bool>::Ok(true);
    }

    auto PollBand(FileId file) -> Result<std::span<const std::byte>> override {
        Collect();
        const auto& read = *files_.at(file);
        if (!read.work.IsNull())
            return Result<std::span<const std::byte>>::Ok({});
        return read.error ? Result<std::span<const std::byte>>::Err(Error(*read.error))
                          : Result<std::span<const std::byte>>::Ok(read.bytes);
    }

    void ReleaseBand(FileId file) noexcept override {
        auto& read = *files_.at(file);
        std::vector<std::byte>().swap(read.bytes);
        buffered_ -= std::exchange(read.reserved, 0);
    }

    void Close(FileId file) noexcept override {
        if (stopped_)
            return;
        files_.at(file)->cancel.store(true);
        Collect();
    }

  private:
    struct File {
        Handle<MaterialTextureSource> generation{};
        std::atomic_bool cancel = false;
        jobs::JobCounter work;
        std::ifstream input; // Open once, then all bands use this file version.
        std::optional<TextureFileLayout> layout;
        std::optional<Error> error;
        std::vector<std::byte> bytes;
        std::uint64_t reserved = 0;
    };

    static void Observe(Result<void> result) noexcept {
        if (result.IsErr())
            DUCT_LOG_ERROR_OBJECT(log::Category{"MaterialTextureReader"}, result.GetError());
    }

    void Collect() noexcept {
        for (auto it = files_.begin(); it != files_.end();) {
            auto& file = *it->second;
            if (!file.work.IsNull() && jobs_.IsComplete(file.work)) {
                auto done = jobs_.Wait(std::exchange(file.work, {}));
                --inFlight_;
                if (done.IsErr())
                    file.error = std::move(done).TakeError();
                if (file.bytes.empty())
                    buffered_ -= std::exchange(file.reserved, 0);
            }
            if (file.work.IsNull() && file.cancel.load()) {
                const auto reserved = file.reserved;
                it = files_.erase(it);
                buffered_ -= reserved;
            } else {
                ++it;
            }
        }
    }

    jobs::JobSystem& jobs_;
    FileId nextFile_ = 1;
    bool stopped_ = false;
    std::uint64_t buffered_ = 0;
    std::uint32_t inFlight_ = 0;
    std::atomic<std::uint64_t> bytesRead_ = 0;
    std::unordered_map<FileId, std::shared_ptr<File>> files_;
};

} // namespace

auto MakeMaterialTextureReader(jobs::JobSystem& jobs)
    -> std::unique_ptr<resource::MaterialTextureReader> {
    return std::make_unique<FileTextureReader>(jobs);
}

} // namespace duct::app
