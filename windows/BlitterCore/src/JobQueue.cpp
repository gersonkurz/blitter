#include "blitter/core/JobQueue.hpp"

#include <algorithm>

namespace blitter::core {

JobQueue::JobQueue() : worker_([this]() { workerLoop(); }) {}

JobQueue::~JobQueue() {
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
        for (auto& job : jobs_) {
            if (job->cancelFlag) {
                job->cancelFlag->cancel();
            }
        }
    }
    cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
}

std::uint64_t JobQueue::enqueue(std::wstring title, WorkFn work, std::function<void(const JobSnapshot&)> onFinished) {
    auto entry = std::make_shared<Entry>();
    entry->cancelFlag = std::make_shared<CancellationFlag>();
    entry->work = std::move(work);
    entry->onFinished = std::move(onFinished);

    std::uint64_t id = 0;
    {
        std::lock_guard lock(mutex_);
        id = nextId_++;
        entry->snapshot.id = id;
        entry->snapshot.title = std::move(title);
        entry->snapshot.state = JobState::Waiting;
        jobs_.push_back(entry);
        pending_.push_back(entry);
    }
    cv_.notify_one();
    notify();
    return id;
}

void JobQueue::cancel(std::uint64_t jobId) {
    {
        std::lock_guard lock(mutex_);
        for (auto& job : jobs_) {
            if (job->snapshot.id == jobId) {
                job->cancelFlag->cancel();
                if (job->snapshot.state == JobState::Waiting) {
                    job->snapshot.state = JobState::Cancelled;
                }
                break;
            }
        }
    }
    notify();
}

void JobQueue::cancelAll() {
    {
        std::lock_guard lock(mutex_);
        for (auto& job : jobs_) {
            job->cancelFlag->cancel();
            if (job->snapshot.state == JobState::Waiting) {
                job->snapshot.state = JobState::Cancelled;
            }
        }
    }
    notify();
}

void JobQueue::clearCompleted() {
    {
        std::lock_guard lock(mutex_);
        jobs_.erase(
            std::remove_if(jobs_.begin(), jobs_.end(), [](const std::shared_ptr<Entry>& e) {
                return e->snapshot.state == JobState::Finished ||
                       e->snapshot.state == JobState::Cancelled ||
                       e->snapshot.state == JobState::Failed;
            }),
            jobs_.end());
    }
    notify();
}

std::vector<JobSnapshot> JobQueue::snapshots() const {
    std::lock_guard lock(mutex_);
    std::vector<JobSnapshot> out;
    out.reserve(jobs_.size());
    for (const auto& j : jobs_) {
        out.push_back(j->snapshot);
    }
    return out;
}

bool JobQueue::hasActiveJobs() const {
    std::lock_guard lock(mutex_);
    return std::any_of(jobs_.begin(), jobs_.end(), [](const std::shared_ptr<Entry>& e) {
        return e->snapshot.state == JobState::Waiting || e->snapshot.state == JobState::Running;
    });
}

void JobQueue::workerLoop() {
    while (true) {
        std::shared_ptr<Entry> current;
        {
            std::unique_lock lock(mutex_);
            cv_.wait(lock, [this]() { return stopping_ || !pending_.empty(); });
            if (stopping_) {
                return;
            }
            current = pending_.front();
            pending_.pop_front();
            if (current->cancelFlag->isCancelled()) {
                current->snapshot.state = JobState::Cancelled;
                continue;
            }
            current->snapshot.state = JobState::Running;
        }
        notify();

        const auto progressCb = [this, current](const FileOpProgress& prog) {
            {
                std::lock_guard lock(mutex_);
                current->snapshot.completedItems = prog.completedItems;
                current->snapshot.totalItems = prog.totalItems;
                current->snapshot.currentItem = prog.currentItem;
            }
            notify();
        };

        FileOpResult res;
        if (current->work) {
            res = current->work(progressCb, *current->cancelFlag);
        }

        JobSnapshot finishedSnap;
        std::function<void(const JobSnapshot&)> finishedCb;
        {
            std::lock_guard lock(mutex_);
            current->snapshot.errors = std::move(res.errors);
            if (res.cancelled || current->cancelFlag->isCancelled()) {
                current->snapshot.state = JobState::Cancelled;
            } else if (!current->snapshot.errors.empty()) {
                current->snapshot.state = JobState::Failed;
            } else {
                current->snapshot.state = JobState::Finished;
            }
            finishedSnap = current->snapshot;
            finishedCb = current->onFinished;
        }
        notify();
        if (finishedCb) {
            finishedCb(finishedSnap);
        }
    }
}

void JobQueue::setOnChange(std::function<void()> callback) {
    std::lock_guard lock(mutex_);
    onChange_ = std::move(callback);
}

void JobQueue::notify() {
    std::function<void()> cb;
    {
        std::lock_guard lock(mutex_);
        cb = onChange_;
    }
    if (cb) {
        cb();
    }
}

} // namespace blitter::core
