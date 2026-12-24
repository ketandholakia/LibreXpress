#pragma once

#include <thread>
#include <vector>

namespace pdffix::detail {
// Internal compositor scheduling only. The launcher parameter permits deterministic
// thread-construction failure testing without exhausting OS resources.
template<class Work, class Launch>
bool runRowWorkers(int rows, int count, Work work, Launch launch) {
    std::vector<std::thread> workers;
    try {
        workers.reserve(static_cast<size_t>(count));
        const int chunk = rows / count + (rows % count != 0);
        for (int t = 0; t < count; ++t) {
            const int begin = t * chunk;
            if (begin >= rows) break;
            const int end = rows - begin < chunk ? rows : begin + chunk;
            workers.emplace_back(launch([work, begin, end] { work(begin, end); }));
        }
    } catch (...) {
        // A vector of joinable threads must never unwind: its destructors terminate.
        // Keep every captured job/output buffer alive until all started workers finish.
        for (auto& worker : workers) if (worker.joinable()) worker.join();
        return false;
    }
    for (auto& worker : workers) worker.join();
    return true;
}
}  // namespace pdffix::detail
