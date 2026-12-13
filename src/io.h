#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace superx {

class File {
 public:
  File() = default;
  ~File();
  File(const File&) = delete;
  File& operator=(const File&) = delete;

  bool OpenRead(const std::string& path, std::string& err);
  bool OpenReadWrite(const std::string& path, bool create, std::string& err);
  bool Create(const std::string& path, bool truncate, std::string& err);
  void Close();

  bool valid() const { return handle_ != nullptr; }
  uint64_t size() const { return size_; }
  bool SetSize(uint64_t size, bool extend, std::string& err);
  bool Sync(std::string& err);

  bool ReadAt(uint64_t offset, void* buf, size_t len, size_t& got, std::string& err);
  bool ReadExact(uint64_t offset, void* buf, size_t len, std::string& err);
  bool WriteAt(uint64_t offset, const void* buf, size_t len, std::string& err);

 private:
  void* handle_ = nullptr;
  uint64_t size_ = 0;
};

struct SparseChunk {
  uint64_t block;
  uint32_t blocks;
  uint16_t type;
  uint64_t data_offset;
  uint32_t fill;
};

class Source {
 public:
  bool Open(const std::string& path, std::string& err);

  bool sparse() const { return sparse_; }
  uint32_t block_size() const { return block_size_; }
  uint64_t size() const { return size_; }
  uint64_t physical_size() const { return physical_; }
  const std::vector<SparseChunk>& chunks() const { return chunks_; }
  const File& file() const { return file_; }

  bool ReadAt(uint64_t offset, void* buf, size_t len, std::string& err);
  bool ReadExact(uint64_t offset, void* buf, size_t len, std::string& err);

 private:
  const SparseChunk* FindChunk(uint64_t block) const;

  File file_;
  bool sparse_ = false;
  uint32_t block_size_ = 0;
  uint64_t size_ = 0;
  uint64_t physical_ = 0;
  std::vector<SparseChunk> chunks_;
};

bool WriteZeros(File& file, uint64_t offset, uint64_t len, std::string& err);
bool CopyRange(Source& src, uint64_t src_offset, File& dst, uint64_t dst_offset, uint64_t len,
               std::string& err);

using ReadFn = std::function<bool(uint64_t offset, void* buf, size_t len, std::string& err)>;

bool WriteSparseImage(const std::string& path, uint64_t total_bytes, uint32_t block_size,
                      const ReadFn& read, std::string& err);

}  // namespace superx
