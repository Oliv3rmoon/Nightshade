# SPDX-License-Identifier: GPL-3.0-or-later
file(READ "${PAUSE_QUEUE_INPUT}" pause_queue_source)
set(pause_queue_anchor [=[    bool TryPop(T& t) noexcept {
        return Pop<PopMode::Try>(t);
    }]=])
string(FIND "${pause_queue_source}" "${pause_queue_anchor}" pause_queue_offset)
if(pause_queue_offset LESS 0)
    message(FATAL_ERROR "Pinned GPU queue TryPop changed")
endif()
set(pause_queue_wait [=[

    bool PopWaitFor(T& item, std::stop_token stop, std::chrono::milliseconds wait) noexcept {
        {
            std::unique_lock lock{consumer.cv_mutex};
            if (!consumer.cv.wait_for(lock, stop, wait, [this] {
                    return consumer.index.load(std::memory_order::relaxed) !=
                           producer.index.load(std::memory_order::acquire);
                })) return false;
        }
        return !stop.stop_requested() && TryPop(item);
    }]=])
string(REPLACE "${pause_queue_anchor}" "${pause_queue_anchor}${pause_queue_wait}"
    pause_queue_source "${pause_queue_source}")
string(REPLACE "#include <atomic>" "#include <atomic>\n#include <chrono>" pause_queue_source "${pause_queue_source}")
write_derived("${PAUSE_QUEUE_OUTPUT}" "${pause_queue_source}")
