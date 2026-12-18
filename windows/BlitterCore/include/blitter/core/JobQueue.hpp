#pragma once

#include "blitter/core/DirectoryListing.hpp"
#include "blitter/core/FileOperations.hpp"

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace blitter::core {

enum class JobState {
    Waiting,
    Running,
    Finished,
    Cancelled,
    Failed,
};

struct JobSnapshot {
    std::uint64_t id = 0;
    std::wstring title;
    JobState state = JobState::Waiting;
    std::size_t completedItems = 0;
    std::size_t totalItems = 0;
    std::wstring currentItem;
    std::vector<FileOpError> errors;
};

/// Single-worker FIFO job queue: file jobs take turns instead of thrashing the disk simultaneously.
class JobQueue {
public:
    using WorkFn = std::function<FileOpResult(const ProgressCallback&, const CancellationFlag&)>;

    JobQueue();
    ~JobQueue();

    JobQueue(const JobQueue&) = delete;
    JobQueue& operator=(const JobQueue&) = delete;

    std::uint64_t enqueue(std::wstring title, WorkFn work, std::function<void(const JobSnapshot&)> onFinished = {});
    void cancel(std::uint64_t jobId);
    void cancelAll();
    void clearCompleted();

    std::vector<JobSnapshot> snapshots() const;
    bool hasActiveJobs() const;

    void setOnChange(std::function<void()> callback);

private:
    struct Entry {
        JobSnapshot snapshot;
        std::shared_ptr<CancellationFlag> cancelFlag;
        WorkFn work;
        std::function<void(const JobSnapshot&)> onFinished;
    };

    void workerLoop();
    void notify();

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    bool stopping_ = false;
    std::uint64_t nextId_ = 1;
    std::vector<std::shared_ptr<Entry>> jobs_;
    std::deque<std::shared_ptr<Entry>> pending_;
    std::function<void()> onChange_;
    std::thread worker_;
};

} // namespace blitter::core
