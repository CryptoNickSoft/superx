#include "io.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cstring>

#include "util.h"

namespace superx {
namespace {

constexpr uint32_t kSparseMagic = 0xED26FF3A;
constexpr uint16_t kChunkRaw = 0xCAC1;
constexpr uint16_t kChunkFill = 0xCAC2;
constexpr uint16_t kChunkDontCare = 0xCAC3;
constexpr uint16_t kChunkCrc32 = 0xCAC4;
constexpr size_t kIoChunk = 1u << 30;
constexpr size_t kCopyChunk = 4u << 20;
constexpr uint32_t kMaxSparseChunkBlocks = 4096;
constexpr uint64_t kSparseWindowBlocks = 256;

bool IsZeroBlock(const uint8_t* p, size_t n) {
  size_t i = 0;
  for (; i + 8 <= n; i += 8) {
    uint64_t v = 0;
    std::memcpy(&v, p + i, 8);
    if (v != 0) return false;
  }
  for (; i < n; ++i) {
    if (p[i] != 0) return false;
  }
  return true;
}

#pragma pack(push, 1)
struct SparseHeader {
  uint32_t magic;
  uint16_t major_version;
  uint16_t minor_version;
  uint16_t file_hdr_sz;
  uint16_t chunk_hdr_sz;
  uint32_t blk_sz;
  uint32_t total_blks;
  uint32_t total_chunks;
  uint32_t image_checksum;
};

struct SparseChunkHeader {
  uint16_t type;
  uint16_t reserved;
  uint32_t chunk_sz;
  uint32_t total_sz;
};
#pragma pack(pop)

std::string LastErrorText(const char* what) {
  DWORD code = GetLastError();
  return Str("%s (код Windows %lu)", what, (unsigned long)code);
}

}  // namespace

File::~File() { Close(); }

void File::Close() {
  if (handle_ != nullptr) {
    CloseHandle(static_cast<HANDLE>(handle_));
    handle_ = nullptr;
  }
  size_ = 0;
}

bool File::OpenRead(const std::string& path, std::string& err) {
  Close();
  HANDLE h = CreateFileW(Utf8ToWide(path).c_str(), GENERIC_READ,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    err = LastErrorText("не удалось открыть файл") + ": " + path;
    return false;
  }
  LARGE_INTEGER li;
  if (!GetFileSizeEx(h, &li)) {
    CloseHandle(h);
    err = LastErrorText("не удалось получить размер файла");
    return false;
  }
  handle_ = h;
  size_ = (uint64_t)li.QuadPart;
  return true;
}

bool File::OpenReadWrite(const std::string& path, bool create, std::string& err) {
  Close();
  HANDLE h = CreateFileW(Utf8ToWide(path).c_str(), GENERIC_READ | GENERIC_WRITE,
                         FILE_SHARE_READ, nullptr, create ? OPEN_ALWAYS : OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    err = LastErrorText("не удалось открыть файл") + ": " + path;
    return false;
  }
  LARGE_INTEGER li;
  if (!GetFileSizeEx(h, &li)) {
    CloseHandle(h);
    err = LastErrorText("не удалось получить размер файла");
    return false;
  }
  handle_ = h;
  size_ = (uint64_t)li.QuadPart;
  return true;
}

bool File::Create(const std::string& path, bool truncate, std::string& err) {
  Close();
  HANDLE h = CreateFileW(Utf8ToWide(path).c_str(), GENERIC_READ | GENERIC_WRITE,
                         FILE_SHARE_READ, nullptr,
                         truncate ? CREATE_ALWAYS : CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    DWORD code = GetLastError();
    if (code == ERROR_FILE_EXISTS || code == ERROR_ALREADY_EXISTS) {
      err = "файл уже существует (используйте --force): " + path;
    } else {
      err = LastErrorText("не удалось создать файл") + ": " + path;
    }
    return false;
  }
  handle_ = h;
  size_ = 0;
  return true;
}

bool File::SetSize(uint64_t size, bool extend, std::string& err) {
  if (!valid()) {
    err = "файл не открыт";
    return false;
  }
  LARGE_INTEGER li;
  li.QuadPart = (LONGLONG)size;
  if (!SetFilePointerEx(static_cast<HANDLE>(handle_), li, nullptr, FILE_BEGIN)) {
    err = LastErrorText("ошибка позиционирования");
    return false;
  }
  if (!SetEndOfFile(static_cast<HANDLE>(handle_))) {
    err = LastErrorText("не удалось изменить размер файла");
    return false;
  }
  size_ = size;
  (void)extend;
  return true;
}

bool File::Sync(std::string& err) {
  if (!valid()) {
    err = "файл не открыт";
    return false;
  }
  if (!FlushFileBuffers(static_cast<HANDLE>(handle_))) {
    err = LastErrorText("ошибка сброса буферов на диск");
    return false;
  }
  return true;
}

bool File::ReadAt(uint64_t offset, void* buf, size_t len, size_t& got, std::string& err) {
  got = 0;
  if (!valid()) {
    err = "файл не открыт";
    return false;
  }
  if (offset >= size_) return true;
  uint64_t available = size_ - offset;
  size_t want = len;
  if ((uint64_t)want > available) want = (size_t)available;

  LARGE_INTEGER li;
  li.QuadPart = (LONGLONG)offset;
  if (!SetFilePointerEx(static_cast<HANDLE>(handle_), li, nullptr, FILE_BEGIN)) {
    err = LastErrorText("ошибка позиционирования");
    return false;
  }
  uint8_t* p = static_cast<uint8_t*>(buf);
  size_t done = 0;
  while (done < want) {
    DWORD chunk = (DWORD)std::min<size_t>(want - done, kIoChunk);
    DWORD read = 0;
    if (!ReadFile(static_cast<HANDLE>(handle_), p + done, chunk, &read, nullptr)) {
      err = LastErrorText("ошибка чтения");
      return false;
    }
    done += read;
    if (read < chunk) break;
  }
  got = done;
  return true;
}

bool File::ReadExact(uint64_t offset, void* buf, size_t len, std::string& err) {
  size_t got = 0;
  if (!ReadAt(offset, buf, len, got, err)) return false;
  if (got != len) {
    err = Str("неожиданный конец файла: нужно %llu байт по смещению %llu, прочитано %llu",
              (unsigned long long)len, (unsigned long long)offset, (unsigned long long)got);
    return false;
  }
  return true;
}

bool File::WriteAt(uint64_t offset, const void* buf, size_t len, std::string& err) {
  if (!valid()) {
    err = "файл не открыт";
    return false;
  }
  LARGE_INTEGER li;
  li.QuadPart = (LONGLONG)offset;
  if (!SetFilePointerEx(static_cast<HANDLE>(handle_), li, nullptr, FILE_BEGIN)) {
    err = LastErrorText("ошибка позиционирования");
    return false;
  }
  const uint8_t* p = static_cast<const uint8_t*>(buf);
  size_t done = 0;
  while (done < len) {
    DWORD chunk = (DWORD)std::min<size_t>(len - done, kIoChunk);
    DWORD written = 0;
    if (!WriteFile(static_cast<HANDLE>(handle_), p + done, chunk, &written, nullptr)) {
      err = LastErrorText("ошибка записи");
      return false;
    }
    if (written == 0) {
      err = "записано 0 байт (диск переполнен?)";
      return false;
    }
    done += written;
  }
  if (offset + len > size_) size_ = offset + len;
  return true;
}

bool Source::Open(const std::string& path, std::string& err) {
  chunks_.clear();
  sparse_ = false;
  block_size_ = 0;
  size_ = 0;
  if (!file_.OpenRead(path, err)) return false;
  physical_ = file_.size();

  if (physical_ < 4) {
    err = "файл слишком мал для образа super: " + path;
    return false;
  }

  uint32_t magic = 0;
  if (!file_.ReadExact(0, &magic, sizeof(magic), err)) return false;
  if (magic != kSparseMagic) {
    size_ = physical_;
    return true;
  }

  SparseHeader hdr{};
  if (!file_.ReadExact(0, &hdr, sizeof(hdr), err)) return false;
  if (hdr.major_version != 1) {
    err = Str("неподдерживаемая версия sparse-образа: %u", (unsigned)hdr.major_version);
    return false;
  }
  if (hdr.file_hdr_sz < sizeof(SparseHeader) || hdr.chunk_hdr_sz < sizeof(SparseChunkHeader)) {
    err = "некорректные заголовки sparse-образа";
    return false;
  }
  if (hdr.blk_sz == 0) {
    err = "некорректный размер блока в sparse-образе";
    return false;
  }

  sparse_ = true;
  block_size_ = hdr.blk_sz;
  size_ = (uint64_t)hdr.total_blks * hdr.blk_sz;

  uint64_t offset = hdr.file_hdr_sz;
  uint64_t block = 0;
  std::vector<uint8_t> hdr_buf(hdr.chunk_hdr_sz);
  for (uint32_t i = 0; i < hdr.total_chunks; ++i) {
    if (offset + hdr.chunk_hdr_sz > physical_) {
      err = Str("повреждён sparse-образ: чанк %u выходит за пределы файла", (unsigned)i);
      return false;
    }
    if (!file_.ReadExact(offset, hdr_buf.data(), hdr_buf.size(), err)) return false;
    SparseChunkHeader ch{};
    std::memcpy(&ch, hdr_buf.data(), sizeof(ch));
    if (ch.total_sz < hdr.chunk_hdr_sz) {
      err = Str("повреждён sparse-образ: чанк %u имеет неверный размер", (unsigned)i);
      return false;
    }
    SparseChunk chunk{};
    chunk.block = block;
    chunk.blocks = ch.chunk_sz;
    chunk.type = ch.type;
    chunk.data_offset = offset + hdr.chunk_hdr_sz;

    if (ch.type == kChunkRaw) {
      if (offset + ch.total_sz > physical_) {
        err = Str("повреждён sparse-образ: данные чанка %u выходят за пределы файла", (unsigned)i);
        return false;
      }
    } else if (ch.type == kChunkFill) {
      uint32_t fill = 0;
      if (!file_.ReadExact(chunk.data_offset, &fill, sizeof(fill), err)) return false;
      chunk.fill = fill;
    } else if (ch.type != kChunkDontCare && ch.type != kChunkCrc32) {
      err = Str("неизвестный тип sparse-чанка 0x%04x", (unsigned)ch.type);
      return false;
    }
    chunks_.push_back(chunk);
    block += ch.chunk_sz;
    offset += ch.total_sz;
  }
  return true;
}

const SparseChunk* Source::FindChunk(uint64_t block) const {
  if (chunks_.empty()) return nullptr;
  size_t lo = 0, hi = chunks_.size();
  while (lo < hi) {
    size_t mid = lo + (hi - lo) / 2;
    if (chunks_[mid].block <= block) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  if (lo == 0) return nullptr;
  const SparseChunk& c = chunks_[lo - 1];
  if (block >= c.block && block < c.block + c.blocks) return &c;
  return nullptr;
}

bool Source::ReadAt(uint64_t offset, void* buf, size_t len, std::string& err) {
  uint8_t* out = static_cast<uint8_t*>(buf);
  if (len == 0) return true;

  if (!sparse_) {
    size_t got = 0;
    if (!file_.ReadAt(offset, out, len, got, err)) return false;
    if (got < len) std::memset(out + got, 0, len - got);
    return true;
  }

  if (offset >= size_) {
    std::memset(out, 0, len);
    return true;
  }

  uint64_t end = offset + len;
  while (offset < end) {
    uint64_t block = offset / block_size_;
    uint32_t inner = (uint32_t)(offset % block_size_);
    const SparseChunk* c = FindChunk(block);
    if (c == nullptr) {
      uint64_t next_block = block + 1;
      uint64_t take = std::min<uint64_t>(end - offset, (next_block * block_size_ - offset));
      std::memset(out, 0, (size_t)take);
      offset += take;
      out += take;
      continue;
    }
    uint64_t chunk_end_block = c->block + c->blocks;
    uint64_t take = std::min<uint64_t>(end - offset, (chunk_end_block * block_size_ - offset));
    if (take == 0) take = end - offset;

    if (c->type == kChunkRaw) {
      uint64_t src_off = c->data_offset + (block - c->block) * (uint64_t)block_size_ + inner;
      if (!file_.ReadExact(src_off, out, (size_t)take, err)) return false;
    } else if (c->type == kChunkFill) {
      uint8_t pattern[4];
      std::memcpy(pattern, &c->fill, 4);
      uint64_t pos = (block - c->block) * (uint64_t)block_size_ + inner;
      for (uint64_t i = 0; i < take; ++i) out[i] = pattern[(pos + i) & 3];
    } else {
      std::memset(out, 0, (size_t)take);
    }
    offset += take;
    out += take;
  }
  return true;
}

bool Source::ReadExact(uint64_t offset, void* buf, size_t len, std::string& err) {
  if (!ReadAt(offset, buf, len, err)) return false;
  if (offset + len > size_) {
    err = Str("неожиданный конец образа: нужно %llu байт по смещению %llu (размер %llu)",
              (unsigned long long)len, (unsigned long long)offset,
              (unsigned long long)size_);
    return false;
  }
  return true;
}

bool WriteZeros(File& file, uint64_t offset, uint64_t len, std::string& err) {
  static const std::vector<uint8_t> kZeros(1 << 20, 0);
  while (len > 0) {
    size_t take = (size_t)std::min<uint64_t>(len, kZeros.size());
    if (!file.WriteAt(offset, kZeros.data(), take, err)) return false;
    offset += take;
    len -= take;
  }
  return true;
}

bool CopyRange(Source& src, uint64_t src_offset, File& dst, uint64_t dst_offset, uint64_t len,
               std::string& err) {
  std::vector<uint8_t> buf(kCopyChunk);
  while (len > 0) {
    size_t take = (size_t)std::min<uint64_t>(len, buf.size());
    if (!src.ReadAt(src_offset, buf.data(), take, err)) return false;
    if (!dst.WriteAt(dst_offset, buf.data(), take, err)) return false;
    src_offset += take;
    dst_offset += take;
    len -= take;
  }
  return true;
}

bool WriteSparseImage(const std::string& path, uint64_t total_bytes, uint32_t block_size,
                      const ReadFn& read, std::string& err) {
  if (total_bytes % block_size != 0) {
    err = "размер образа не кратен размеру блока sparse";
    return false;
  }
  File out;
  if (!out.Create(path, true, err)) return false;

  SparseHeader hdr{};
  hdr.magic = kSparseMagic;
  hdr.major_version = 1;
  hdr.minor_version = 0;
  hdr.file_hdr_sz = (uint16_t)sizeof(SparseHeader);
  hdr.chunk_hdr_sz = (uint16_t)sizeof(SparseChunkHeader);
  hdr.blk_sz = block_size;
  hdr.total_blks = (uint32_t)(total_bytes / block_size);
  hdr.total_chunks = 0;
  hdr.image_checksum = 0;

  if (!out.WriteAt(0, &hdr, sizeof(hdr), err)) return false;
  uint64_t offset = sizeof(hdr);
  uint32_t chunk_count = 0;

  std::vector<uint8_t> pending;
  pending.reserve(1u << 20);
  uint32_t pending_blocks = 0;
  uint32_t zero_blocks = 0;

  auto flush_raw = [&]() -> bool {
    if (pending_blocks == 0) return true;
    SparseChunkHeader ch{};
    ch.type = kChunkRaw;
    ch.chunk_sz = pending_blocks;
    ch.total_sz = (uint32_t)(sizeof(ch) + pending.size());
    if (!out.WriteAt(offset, &ch, sizeof(ch), err)) return false;
    if (!out.WriteAt(offset + sizeof(ch), pending.data(), pending.size(), err)) return false;
    offset += ch.total_sz;
    ++chunk_count;
    pending.clear();
    pending_blocks = 0;
    return true;
  };

  auto flush_zero = [&]() -> bool {
    if (zero_blocks == 0) return true;
    SparseChunkHeader ch{};
    ch.type = kChunkDontCare;
    ch.chunk_sz = zero_blocks;
    ch.total_sz = sizeof(ch);
    if (!out.WriteAt(offset, &ch, sizeof(ch), err)) return false;
    offset += ch.total_sz;
    ++chunk_count;
    zero_blocks = 0;
    return true;
  };

  uint64_t blocks_total = total_bytes / block_size;
  std::vector<uint8_t> window;
  for (uint64_t base = 0; base < blocks_total; base += kSparseWindowBlocks) {
    uint64_t count = blocks_total - base;
    if (count > kSparseWindowBlocks) count = kSparseWindowBlocks;
    window.resize((size_t)(count * block_size));
    if (!read(base * block_size, window.data(), window.size(), err)) return false;

    for (uint64_t j = 0; j < count; ++j) {
      const uint8_t* blk = window.data() + (size_t)j * block_size;
      if (IsZeroBlock(blk, block_size)) {
        if (!flush_raw()) return false;
        ++zero_blocks;
        if (zero_blocks >= kMaxSparseChunkBlocks) {
          if (!flush_zero()) return false;
        }
      } else {
        if (!flush_zero()) return false;
        pending.insert(pending.end(), blk, blk + block_size);
        ++pending_blocks;
        if (pending_blocks >= kMaxSparseChunkBlocks) {
          if (!flush_raw()) return false;
        }
      }
    }
  }
  if (!flush_raw()) return false;
  if (!flush_zero()) return false;

  hdr.total_chunks = chunk_count;
  if (!out.WriteAt(0, &hdr, sizeof(hdr), err)) return false;
  if (!out.SetSize(offset, true, err)) return false;
  if (!out.Sync(err)) return false;
  return true;
}

}  // namespace superx
