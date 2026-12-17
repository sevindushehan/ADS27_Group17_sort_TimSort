#include "timsort.hpp"

namespace heritage {

namespace {
struct IntLess {
    bool operator()(int a, int b) const noexcept { return a < b; }
};
} // namespace

void sort(SortBuffer& buf, SortMetrics& m) {
    ScopedTimer timer(m.elapsed_us);  // adds this call's wall-clock time
    timsort::sort(buf.begin(), buf.end(), IntLess{}, m);
}

} // namespace heritage
