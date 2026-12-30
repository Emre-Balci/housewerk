#include "features/memory/memory_job.hpp"

#include <utility>

namespace house::memory {

MemoryJob::MemoryJob(platform::SystemRoots roots, const std::uint32_t uid, const bool root, FreeHooks hooks)
    : roots_{std::move(roots)}, uid_{uid}, root_{root}, hooks_{std::move(hooks)} {}

MemoryJob::~MemoryJob() {
    if (thread_.joinable()) {
        thread_.join();
    }
}

bool MemoryJob::refresh(const std::size_t top) {
    return start({}, false, top);
}

bool MemoryJob::free(std::vector<FreeAction> actions, const std::size_t top) {
    return start(std::move(actions), true, top);
}

bool MemoryJob::busy() const {
    const std::scoped_lock lock{mutex_};
    return busy_;
}

JobView MemoryJob::view() const {
    const std::scoped_lock lock{mutex_};
    return view_;
}

bool MemoryJob::start(std::vector<FreeAction> actions, const bool free_up, const std::size_t top) {
    {
        const std::scoped_lock lock{mutex_};
        if (busy_) {
            return false;
        }
        busy_ = true;
    }
    // The previous action's thread has finished (busy_ was false), so joining it does not wait.
    if (thread_.joinable()) {
        thread_.join();
    }
    thread_ = std::thread{[this, actions = std::move(actions), free_up, top]() { work(actions, free_up, top); }};
    return true;
}

void MemoryJob::work(const std::vector<FreeAction>& actions, const bool free_up, const std::size_t top) {
    const FreeContext context{detect_context(roots_, uid_, root_)};
    FreeResult freed{};
    if (free_up) {
        freed = memory::free_up(roots_, context, actions, hooks_);
    }
    StatusOptions options{};
    options.top = top;
    MemoryStatus status{read_status(roots_, options)};
    const std::scoped_lock lock{mutex_};
    view_.status = std::move(status);
    view_.context = context;
    ++view_.refreshes;
    if (free_up) {
        view_.freed = std::move(freed);
        ++view_.frees;
    }
    busy_ = false;
}

}  // namespace house::memory
