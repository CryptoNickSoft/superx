#pragma once

#include <cstddef>
#include <cstdint>

namespace superx {

class Sha256 {
 public:
  Sha256();
  void Reset();
  void Update(const void* data, size_t len);
  void Final(uint8_t out[32]);

  static void Hash(const void* data, size_t len, uint8_t out[32]);

 private:
  void Transform(const uint8_t block[64]);

  uint32_t h_[8];
  uint8_t buf_[64];
  size_t buflen_;
  uint64_t total_bits_;
};

}  // namespace superx
