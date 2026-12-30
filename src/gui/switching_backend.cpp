#include "gui/switching_backend.hpp"

#include <utility>

namespace house::gui {

SwitchingBackend::SwitchingBackend(std::unique_ptr<Backend> first) : current_{std::move(first)} {}

SwitchingBackend::~SwitchingBackend() {
    current_.reset();
    for (std::thread& thread : retiring_) {
        if (thread.joinable()) {
            thread.join();
        }
    }
}

void SwitchingBackend::replace(std::unique_ptr<Backend> next) {
    std::unique_ptr<Backend> old{std::move(current_)};
    current_ = std::move(next);
    if (old != nullptr) {
        // The thread owns the old engine alone, so its destructor never runs on the window's thread.
        retiring_.emplace_back([retired = std::move(old)]() mutable { retired.reset(); });
    }
}

RequestId SwitchingBackend::scan(ScanRequest request) {
    return current_->scan(std::move(request));
}

RequestId SwitchingBackend::plan(PlanRequest request) {
    return current_->plan(std::move(request));
}

RequestId SwitchingBackend::clean(std::string plan_id, const bool snapshot) {
    return current_->clean(std::move(plan_id), snapshot);
}

void SwitchingBackend::cancel(const RequestId id) {
    current_->cancel(id);
}

std::vector<Event> SwitchingBackend::poll() {
    return current_->poll();
}

}  // namespace house::gui
