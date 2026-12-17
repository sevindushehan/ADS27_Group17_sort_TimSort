#include "sort_buffer.hpp"

namespace heritage {

// our choice: a zero-size buffer holds nullptr instead of a zero-length allocation.
SortBuffer::SortBuffer(std::size_t n)
    : data(n ? new int[n]() : nullptr), size(n) {}

SortBuffer::~SortBuffer() { delete[] data; }

SortBuffer::SortBuffer(const SortBuffer& other)
    : data(other.size ? new int[other.size] : nullptr), size(other.size) {
    for (std::size_t i = 0; i < size; ++i) data[i] = other.data[i];
}

SortBuffer& SortBuffer::operator=(const SortBuffer& other) {
    if (this == &other) return *this;
    int* fresh = other.size ? new int[other.size] : nullptr;  // allocate first: strong guarantee
    for (std::size_t i = 0; i < other.size; ++i) fresh[i] = other.data[i];
    delete[] data;
    data = fresh;
    size = other.size;
    return *this;
}

SortBuffer::SortBuffer(SortBuffer&& other) noexcept : data(other.data), size(other.size) {
    other.data = nullptr;
    other.size = 0;
}

SortBuffer& SortBuffer::operator=(SortBuffer&& other) noexcept {
    if (this == &other) return *this;
    delete[] data;
    data = other.data;
    size = other.size;
    other.data = nullptr;
    other.size = 0;
    return *this;
}

} // namespace heritage
