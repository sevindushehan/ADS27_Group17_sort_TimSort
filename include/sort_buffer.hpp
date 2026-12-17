#pragma once
// SortBuffer: the common container required by the ADS27 "Sorting and merging"
// interface (slide 10 of the brief). It owns one contiguous raw heap array of int.
//
// Required by the brief: int* data, size_t size, explicit SortBuffer(size_t),
// ~SortBuffer(), int* begin() noexcept, int* end() noexcept.
// Our additions (marked "our choice"): const begin/end, length(), operator[],
// and the rest of the rule of five so the class can never double-free.

#include <cstddef>

namespace heritage {

class SortBuffer {
public:
    explicit SortBuffer(std::size_t size);
    ~SortBuffer();

    // our choice: deep copy + move, so ownership of the raw array is always unique.
    SortBuffer(const SortBuffer& other);
    SortBuffer& operator=(const SortBuffer& other);
    SortBuffer(SortBuffer&& other) noexcept;
    SortBuffer& operator=(SortBuffer&& other) noexcept;

    int* begin() noexcept { return data; }
    int* end() noexcept { return data + size; }
    const int* begin() const noexcept { return data; }
    const int* end() const noexcept { return data + size; }

    std::size_t length() const noexcept { return size; }   // our choice
    int& operator[](std::size_t i) noexcept { return data[i]; }
    const int& operator[](std::size_t i) const noexcept { return data[i]; }

private:
    int* data;
    std::size_t size;
};

} // namespace heritage
