#include "commands.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <set>

#include "io.h"
#include "lp.h"
#include "project.h"
#include "sha256.h"
#include "util.h"

namespace superx {

const char* kVersion = "1.5";

namespace {

constexpr size_t kCopyBuffer = 4u << 20;

bool ProgressToPipe() {
  static int value = -1;
  if (value < 0) {
    char buf[8] = {0};
    DWORD n = GetEnvironmentVariableA("SUPERX_PROGRESS", buf, (DWORD)sizeof(buf));
    value = (n > 0 && buf[0] != '0') ? 1 : 0;
  }
  return value == 1;
}

class Progress {
 public:
  explicit Progress(uint64_t total) : total_(total), last_(GetTickCount64()) {
    pipe_ = ProgressToPipe();
    active_ = total_ > 0 && (pipe_ || StdoutIsConsole());
  }
  ~Progress() { Finish(); }

  void Add(uint64_t bytes) {
    done_ += bytes;
    if (!active_) return;
    const uint64_t now = GetTickCount64();
    if (now - last_ < 150 && done_ < total_) return;
    last_ = now;
    Show();
  }

  void Finish() {
    if (!active_ || !shown_) return;
    if (!pipe_) Print("\r" + std::string(72, ' ') + "\r");
    shown_ = false;
  }

 private:
  void Show() {
    unsigned percent = total_ == 0 ? 100 : (unsigned)((done_ * 100) / total_);
    if (percent > 100) percent = 100;
    if (pipe_) {
      std::fprintf(stderr, "@progress %llu %llu\n", (unsigned long long)done_,
                   (unsigned long long)total_);
      std::fflush(stderr);
    } else {
      Print(Str("\r  %3u%%  %s из %s", percent, HumanSize(done_).c_str(),
                HumanSize(total_).c_str()));
    }
    shown_ = true;
  }

  uint64_t total_ = 0;
  uint64_t done_ = 0;
  uint64_t last_ = 0;
  bool active_ = false;
  bool shown_ = false;
  bool pipe_ = false;
};

bool SamePath(const std::string& a, const std::string& b);

struct ParsedArgs {
  std::vector<std::string> positional;
  std::map<std::string, std::string> values;
  std::set<std::string> switches;
  std::string error;
};

ParsedArgs ParseArgs(const std::vector<std::string>& args, const std::set<std::string>& value_opts,
                     const std::set<std::string>& switch_opts,
                     const std::set<std::string>& optional_value_opts = {}) {
  static const std::map<std::string, std::string> kAliases = {
      {"-o", "output"}, {"-s", "slot"},   {"-d", "device-size"}, {"-f", "force"},
      {"-l", "layout"}, {"-t", "template"}, {"-p", "project"},   {"-h", "help"},
      {"-m", "manifest"}, {"-b", "block-size"}};

  ParsedArgs out;
  size_t i = 0;
  while (i < args.size()) {
    const std::string& a = args[i];
    std::string key;
    std::string value;
    bool has_value = false;

    if (a.size() > 2 && a[0] == '-' && a[1] == '-') {
      std::string body = a.substr(2);
      size_t eq = body.find('=');
      if (eq != std::string::npos) {
        key = body.substr(0, eq);
        value = body.substr(eq + 1);
        has_value = true;
      } else {
        key = body;
      }
    } else if (a.size() >= 2 && a[0] == '-' && a[1] != '-') {
      std::string short_key = a.substr(0, 2);
      auto it = kAliases.find(short_key);
      if (it == kAliases.end()) {
        out.error = "неизвестная опция " + short_key;
        return out;
      }
      key = it->second;
      std::string rest = a.substr(2);
      if (!rest.empty()) {
        if (rest[0] == '=') rest.erase(0, 1);
        value = rest;
        has_value = true;
      }
    } else {
      out.positional.push_back(a);
      ++i;
      continue;
    }

    if (value_opts.count(key) != 0) {
      if (!has_value) {
        if (i + 1 >= args.size()) {
          out.error = "опция --" + key + " требует значения";
          return out;
        }
        value = args[++i];
      }
      out.values[key] = value;
    } else if (optional_value_opts.count(key) != 0) {
      if (has_value) {
        out.values[key] = value;
      } else {
        out.switches.insert(key);
      }
    } else if (switch_opts.count(key) != 0) {
      if (has_value) {
        out.error = "опция --" + key + " не принимает значения";
        return out;
      }
      out.switches.insert(key);
    } else {
      out.error = "неизвестная опция --" + key;
      return out;
    }
    ++i;
  }
  return out;
}

std::string SlotSuffix(uint32_t slot) { return slot == 0 ? "_a" : "_b"; }

std::string HashedPrefix(const std::string& hex) {
  if (hex.size() < 16) return hex;
  return hex.substr(0, 16) + "...";
}

std::vector<std::string> SplitPartitionSpec(const std::string& spec) {
  std::vector<std::string> names;
  std::string token;
  for (size_t i = 0; i <= spec.size(); ++i) {
    const char c = i < spec.size() ? spec[i] : ',';
    if (c == ',' || c == ';' || c == ' ' || c == '\t') {
      if (!token.empty()) {
        names.push_back(token);
        token.clear();
      }
    } else {
      token.push_back(c);
    }
  }
  return names;
}

bool PartitionSpecMatches(const std::string& spec, const std::string& name) {
  if (spec.empty()) return true;
  for (const auto& token : SplitPartitionSpec(spec)) {
    if (token == "*" || token == name) return true;
  }
  return false;
}

bool ParseSlotOption(const ParsedArgs& parsed, uint32_t& slot, std::string& err) {
  auto it = parsed.values.find("slot");
  if (it == parsed.values.end()) {
    slot = 0;
    return true;
  }
  if (!ParseU32(it->second, slot)) {
    err = "некорректное значение --slot: " + it->second;
    return false;
  }
  return true;
}

struct SuperImage {
  Source source;
  Geometry geometry;
  uint32_t geometry_struct_size = 52;
  bool geometry_checksum_ok = false;
};

bool OpenSuper(const std::string& path, bool check, SuperImage& out, std::string& err) {
  if (!out.source.Open(path, err)) return false;

  std::string primary_err;
  if (ReadGeometry(out.source, kReservedBytes, out.geometry, out.geometry_struct_size, check,
                   out.geometry_checksum_ok, primary_err)) {
    return true;
  }
  std::string backup_err;
  if (ReadGeometry(out.source, kReservedBytes + kGeometryBlockSize, out.geometry,
                   out.geometry_struct_size, check, out.geometry_checksum_ok, backup_err)) {
    PrintErr("предупреждение: основная копия геометрии не читается, взята резервная");
    return true;
  }
  err = "не удалось прочитать геометрию super.\n  основная: " + primary_err +
        "\n  резервная: " + backup_err;
  return false;
}

bool LoadMeta(SuperImage& sup, uint32_t slot, bool check, Meta& meta, bool& checksum_ok,
              uint32_t& serialized_size, std::string& err) {
  if (slot >= sup.geometry.metadata_slot_count) {
    err = Str("слот метаданных %u отсутствует (всего слотов: %u)", (unsigned)slot,
              (unsigned)sup.geometry.metadata_slot_count);
    return false;
  }
  std::string primary_err;
  if (ReadMetadata(sup.source, sup.geometry, PrimaryMetadataOffset(sup.geometry, slot), meta, check,
                   checksum_ok, serialized_size, primary_err)) {
    return true;
  }
  std::string backup_err;
  if (ReadMetadata(sup.source, sup.geometry, BackupMetadataOffset(sup.geometry, slot), meta, check,
                   checksum_ok, serialized_size, backup_err)) {
    PrintErr(Str("предупреждение: основная копия метаданных слота %u не читается, взята резервная",
                 (unsigned)slot));
    return true;
  }
  err = Str("не удалось прочитать метаданные слота %u.\n  основная: %s\n  резервная: %s",
            (unsigned)slot, primary_err.c_str(), backup_err.c_str());
  return false;
}

uint64_t DeclaredDeviceSize(const SuperImage& sup, const Meta& meta) {
  if (!meta.block_devices.empty() && meta.block_devices[0].size != 0) {
    return meta.block_devices[0].size;
  }
  return sup.source.size();
}

bool CopyAndHash(Source& src, uint64_t src_offset, File& dst, uint64_t dst_offset, uint64_t length,
                 Sha256* hash, Progress* progress, std::string& err) {
  std::vector<uint8_t> buf(kCopyBuffer);
  while (length > 0) {
    size_t take = (size_t)std::min<uint64_t>(length, buf.size());
    if (!src.ReadAt(src_offset, buf.data(), take, err)) return false;
    if (hash != nullptr) hash->Update(buf.data(), take);
    if (!dst.WriteAt(dst_offset, buf.data(), take, err)) return false;
    if (progress != nullptr) progress->Add(take);
    src_offset += take;
    dst_offset += take;
    length -= take;
  }
  return true;
}

void HashZeros(Sha256& hash, uint64_t length) {
  static const std::vector<uint8_t> kZeros(kCopyBuffer, 0);
  while (length > 0) {
    size_t take = (size_t)std::min<uint64_t>(length, kZeros.size());
    hash.Update(kZeros.data(), take);
    length -= take;
  }
}

std::string Sha256ToHex(const uint8_t digest[32]) { return Hex(digest, 32); }

bool HashFile(File& file, uint8_t out[32], std::string& err) {
  Sha256 hash;
  std::vector<uint8_t> buf(kCopyBuffer);
  uint64_t offset = 0;
  uint64_t total = file.size();
  while (offset < total) {
    size_t take = (size_t)std::min<uint64_t>(total - offset, buf.size());
    size_t got = 0;
    if (!file.ReadAt(offset, buf.data(), take, got, err)) return false;
    if (got != take) {
      err = "не удалось прочитать файл образа целиком";
      return false;
    }
    hash.Update(buf.data(), got);
    offset += got;
  }
  hash.Final(out);
  return true;
}

bool HashPartitionImage(File& img, const Meta& meta, size_t index, uint8_t out[32],
                        std::string& err) {
  const auto& part = meta.partitions[index];
  Sha256 hash;
  std::vector<uint8_t> buf(kCopyBuffer);
  uint64_t logical = 0;
  for (uint32_t e = 0; e < part.num_extents; ++e) {
    const auto& ext = meta.extents[size_t(part.first_extent_index) + e];
    const uint64_t bytes = ext.num_sectors * kSectorSize;
    if (ext.target_type == kTargetLinear) {
      uint64_t offset = logical;
      uint64_t remaining = bytes;
      while (remaining > 0) {
        size_t take = (size_t)std::min<uint64_t>(remaining, buf.size());
        size_t got = 0;
        if (!img.ReadAt(offset, buf.data(), take, got, err)) return false;
        if (got != take) {
          err = "образ раздела короче суммы extents";
          return false;
        }
        hash.Update(buf.data(), take);
        offset += take;
        remaining -= take;
      }
    } else {
      HashZeros(hash, bytes);
    }
    logical += bytes;
  }
  hash.Final(out);
  return true;
}

struct Segment {
  uint64_t start;
  uint64_t length;
  size_t partition;
  uint64_t image_offset;
};

std::vector<Segment> BuildSegments(const Meta& meta) {
  std::vector<Segment> segments;
  for (size_t p = 0; p < meta.partitions.size(); ++p) {
    const auto& part = meta.partitions[p];
    uint64_t logical = 0;
    for (uint32_t i = 0; i < part.num_extents; ++i) {
      const auto& ext = meta.extents[part.first_extent_index + i];
      uint64_t bytes = ext.num_sectors * kSectorSize;
      if (ext.target_type == kTargetLinear) {
        Segment seg;
        seg.start = ext.target_data * kSectorSize;
        seg.length = bytes;
        seg.partition = p;
        seg.image_offset = logical;
        segments.push_back(seg);
      }
      logical += bytes;
    }
  }
  std::sort(segments.begin(), segments.end(),
            [](const Segment& a, const Segment& b) { return a.start < b.start; });
  return segments;
}

bool ReadFromSegments(const std::vector<Segment>& segments,
                      const std::vector<std::unique_ptr<File>>& images, uint64_t offset, void* buf,
                      size_t len, std::string& err) {
  std::memset(buf, 0, len);
  if (segments.empty()) return true;
  uint64_t end = offset + len;
  auto it = std::upper_bound(segments.begin(), segments.end(), offset,
                             [](uint64_t value, const Segment& seg) { return value < seg.start; });
  if (it != segments.begin()) --it;
  for (; it != segments.end() && it->start < end; ++it) {
    uint64_t seg_end = it->start + it->length;
    if (seg_end <= offset) continue;
    uint64_t from = std::max(offset, it->start);
    uint64_t to = std::min(end, seg_end);
    if (to <= from) continue;
    File& img = *images[it->partition];
    uint64_t src_off = it->image_offset + (from - it->start);
    size_t got = 0;
    if (!img.ReadAt(src_off, static_cast<uint8_t*>(buf) + (from - offset), (size_t)(to - from), got,
                    err)) {
      return false;
    }
  }
  return true;
}

bool WriteRawSegments(const std::vector<Segment>& segments,
                      const std::vector<std::unique_ptr<File>>& images, File& out,
                      Progress* progress, std::string& err) {
  std::vector<uint8_t> buf(kCopyBuffer);
  for (const auto& seg : segments) {
    uint64_t remaining = seg.length;
    uint64_t src_off = seg.image_offset;
    uint64_t dst_off = seg.start;
    File& img = *images[seg.partition];
    while (remaining > 0) {
      size_t take = (size_t)std::min<uint64_t>(remaining, buf.size());
      size_t got = 0;
      if (!img.ReadAt(src_off, buf.data(), take, got, err)) return false;
      if (got == 0) break;
      if (!out.WriteAt(dst_off, buf.data(), got, err)) return false;
      if (progress != nullptr) progress->Add(got);
      src_off += got;
      dst_off += got;
      remaining -= got;
    }
  }
  return true;
}

bool BuildHeaderRegion(const Geometry& geometry, const Meta& meta, std::vector<uint8_t>& out,
                       std::string& err) {
  std::vector<uint8_t> serialized;
  if (!SerializeMetadata(meta, serialized, err)) return false;
  if (serialized.size() > geometry.metadata_max_size) {
    err = Str("метаданные занимают %llu байт, а metadata_max_size = %u. Увеличьте "
              "metadata_max_size в проекте",
              (unsigned long long)serialized.size(), (unsigned)geometry.metadata_max_size);
    return false;
  }

  out.assign((size_t)TotalMetadataSize(geometry), 0);
  uint8_t geometry_block[kGeometryBlockSize];
  SerializeGeometryBlock(geometry, geometry_block);
  std::memcpy(out.data() + kReservedBytes, geometry_block, kGeometryBlockSize);
  std::memcpy(out.data() + kReservedBytes + kGeometryBlockSize, geometry_block,
              kGeometryBlockSize);

  std::vector<uint8_t> padded(geometry.metadata_max_size, 0);
  std::memcpy(padded.data(), serialized.data(), serialized.size());
  for (uint32_t slot = 0; slot < geometry.metadata_slot_count; ++slot) {
    uint64_t primary = PrimaryMetadataOffset(geometry, slot);
    uint64_t backup = BackupMetadataOffset(geometry, slot);
    if (primary + padded.size() > out.size() || backup + padded.size() > out.size()) {
      err = "область метаданных не вмещает все слоты";
      return false;
    }
    std::memcpy(out.data() + primary, padded.data(), padded.size());
    std::memcpy(out.data() + backup, padded.data(), padded.size());
  }
  return true;
}

int ReportProblems(const std::vector<std::string>& problems) {
  bool fatal = false;
  for (const auto& p : problems) {
    if (StartsWith(p, "ошибка")) {
      PrintErr(p);
      fatal = true;
    } else {
      PrintLine(p);
    }
  }
  return fatal ? 1 : 0;
}

}  // namespace

void PrintVersion() { PrintLine(Str("superx %s", kVersion)); }

void PrintHelp() {
  PrintLine("superx " + std::string(kVersion) +
            " — разборка и сборка раздела Android Super (dynamic partitions)");
  PrintLine("");
  PrintLine("Использование:");
  PrintLine("  superx dump   <super.img> [--slot N|all] [--no-check]");
  PrintLine("  superx unpack <super.img> -o <каталог> [--slot N] [--suffix] [--only <разделы>] "
            "[--hash] [--no-check] [--force]");
  PrintLine("  superx extract <super.img> <раздел> -o <файл> [--slot N] [--force]");
  PrintLine("  superx make   <проект.txt> -o <super.img> [--layout exact|auto] [--device-size N|auto]");
  PrintLine("                [--sparse] [--template <образ>] [--dry-run] [--check-images] "
            "[--no-grow-groups] [--save-project] [--force]");
  PrintLine("  superx verify <super.img> [--project <проект.txt>] [--against <образ>] [--slot N]");
  PrintLine("  superx refresh <проект.txt>");
  PrintLine("  superx join   <часть.0> [-o <образ>] [--manifest <файл>] [--no-manifest] [--force]");
  PrintLine("  superx split  <образ> -o <префикс> [--part-size N | --manifest <файл>] [--force]");
  PrintLine("  superx remove <проект.txt> <раздел> [<раздел> ...]");
  PrintLine("  superx doctor [<путь>]");
  PrintLine("  superx selftest");
  PrintLine("");
  PrintLine("  --hash            считать sha256 каждого раздела при распаковке (медленнее)");
  PrintLine("  --check-images    сверять sha256 образов перед сборкой (медленнее)");
  PrintLine("  --no-grow-groups  не расширять group maximum_size автоматически");
  PrintLine("  --save-project    сохранить раскладку (--layout auto) в файл проекта");
  PrintLine("  --rw[=разделы]    снять атрибут readonly (без списка — у всех разделов)");
  PrintLine("  --ro[=разделы]    вернуть атрибут readonly");
  PrintLine("  --device-size auto  подобрать размер super по последнему концу extents");
  PrintLine("");
  PrintLine("Размеры можно задавать с суффиксами: 8G, 512M, 65536.");
  PrintLine("");
  PrintLine("Пример полного цикла:");
  PrintLine("  superx unpack super.img -o work");
  PrintLine("  notepad work\\super.project.txt");
  PrintLine("  superx make work\\super.project.txt -o super.new.img");
  PrintLine("  superx verify super.new.img --project work\\super.project.txt --against super.img");
}

int CmdDump(const std::vector<std::string>& args) {
  ParsedArgs parsed = ParseArgs(args, {"slot"}, {"no-check", "tsv", "help"});
  if (!parsed.error.empty()) {
    PrintErr(parsed.error);
    return 2;
  }
  if (parsed.switches.count("help") != 0 || parsed.positional.empty()) {
    PrintLine("superx dump <super.img> [--slot N|all] [--no-check]");
    return parsed.positional.empty() ? 2 : 0;
  }

  const bool check = parsed.switches.count("no-check") == 0;
  bool all_slots = false;
  auto slot_it = parsed.values.find("slot");
  if (slot_it != parsed.values.end() && ToLower(Trim(slot_it->second)) == "all") all_slots = true;
  uint32_t slot = 0;
  std::string err;
  if (!all_slots && !ParseSlotOption(parsed, slot, err)) {
    PrintErr(err);
    return 2;
  }

  const std::string path = parsed.positional[0];
  SuperImage sup;
  if (!OpenSuper(path, check, sup, err)) {
    PrintErr(err);
    return 1;
  }

  Meta meta;
  bool checksum_ok = false;
  uint32_t serialized_size = 0;
  if (!LoadMeta(sup, slot, check, meta, checksum_ok, serialized_size, err)) {
    PrintErr(err);
    return 1;
  }

  if (parsed.switches.count("tsv") != 0) {
    for (const auto& dev : meta.block_devices) {
      PrintLine(Str("@device\t%s\t%llu\t%llu\t%llu",
                    NameOf(dev.partition_name, sizeof(dev.partition_name)).c_str(),
                    (unsigned long long)dev.size,
                    (unsigned long long)(dev.first_logical_sector * kSectorSize),
                    (unsigned long long)dev.alignment));
    }
    for (const auto& grp : meta.groups) {
      PrintLine(Str("@group\t%s\t%llu\t%u", NameOf(grp.name, sizeof(grp.name)).c_str(),
                    (unsigned long long)grp.maximum_size, (unsigned)grp.flags));
    }
    for (size_t i = 0; i < meta.partitions.size(); ++i) {
      const auto& part = meta.partitions[i];
      std::string group;
      if (part.group_index < meta.groups.size()) {
        group = NameOf(meta.groups[part.group_index].name,
                       sizeof(meta.groups[part.group_index].name));
      }
      PrintLine(Str("@partition\t%s\t%s\t%llu\t%u\t%u",
                    NameOf(part.name, sizeof(part.name)).c_str(), group.c_str(),
                    (unsigned long long)PartitionSizeBytes(meta, i), (unsigned)part.attributes,
                    (unsigned)part.num_extents));
    }
    return 0;
  }

  const uint64_t device_size = DeclaredDeviceSize(sup, meta);

  PrintLine("superx " + std::string(kVersion));
  PrintLine("образ: " + path);
  if (sup.source.sparse()) {
    PrintLine(Str("  контейнер: Android sparse (блок %u), логический размер %s, на диске %s",
                  (unsigned)sup.source.block_size(), HumanSize(sup.source.size()).c_str(),
                  HumanSize(sup.source.physical_size()).c_str()));
  } else {
    PrintLine("  контейнер: raw, размер " + HumanSize(sup.source.physical_size()));
  }
  PrintLine(Str("геометрия: metadata_max_size=%u, слотов=%u, logical_block_size=%u, "
                "struct=%u, контрольная сумма %s",
                (unsigned)sup.geometry.metadata_max_size,
                (unsigned)sup.geometry.metadata_slot_count,
                (unsigned)sup.geometry.logical_block_size, (unsigned)sup.geometry_struct_size,
                sup.geometry_checksum_ok ? "OK" : "НЕ СОВПАЛА"));
  PrintLine(Str("  конец области метаданных: сектор %llu (%s)",
                (unsigned long long)MetadataEndSector(sup.geometry),
                HumanSize(TotalMetadataSize(sup.geometry)).c_str()));

  if (all_slots) {
    PrintLine(Str("слоты метаданных: %u", (unsigned)sup.geometry.metadata_slot_count));
    for (uint32_t s = 0; s < sup.geometry.metadata_slot_count; ++s) {
      Meta slot_meta;
      bool slot_ok = false;
      uint32_t slot_used = 0;
      std::string slot_err;
      if (s == slot) {
        slot_meta = meta;
        slot_ok = checksum_ok;
        slot_used = serialized_size;
      } else if (!LoadMeta(sup, s, check, slot_meta, slot_ok, slot_used, slot_err)) {
        PrintLine(Str("  [%u] нет метаданных: %s", (unsigned)s, slot_err.c_str()));
        continue;
      }
      uint64_t slot_total = 0;
      for (size_t i = 0; i < slot_meta.partitions.size(); ++i) {
        slot_total += PartitionSizeBytes(slot_meta, i);
      }
      PrintLine(Str("  [%u] 10.%u, flags=0x%x, таблицы %llu байт, контрольные суммы %s, "
                    "разделов %u, %s",
                    (unsigned)s, (unsigned)slot_meta.minor_version, (unsigned)slot_meta.flags,
                    (unsigned long long)(slot_used - slot_meta.header_size),
                    slot_ok ? "OK" : "НЕ СОВПАЛИ", (unsigned)slot_meta.partitions.size(),
                    HumanSize(slot_total).c_str()));
    }
    PrintLine("");
  }

  PrintLine(Str("метаданные слота %u: версия 10.%u, заголовок %u, flags=0x%x, таблицы %llu байт, "
                "контрольные суммы %s",
                (unsigned)slot, (unsigned)meta.minor_version, (unsigned)meta.header_size,
                (unsigned)meta.flags,
                (unsigned long long)(serialized_size - meta.header_size),
                checksum_ok ? "OK" : "НЕ СОВПАЛИ"));
  if (meta.minor_version >= 2 && (meta.flags & 1) != 0) {
    PrintLine("  header flags: VIRTUAL_AB_DEVICE");
  }
  if (meta.minor_version >= 2 && (meta.flags & 2) != 0) {
    PrintLine("  header flags: OVERLAYS_ACTIVE");
  }

  PrintLine(Str("block devices: %u", (unsigned)meta.block_devices.size()));
  for (size_t i = 0; i < meta.block_devices.size(); ++i) {
    const auto& dev = meta.block_devices[i];
    PrintLine(Str("  [%u] %s: размер %s, first_logical_sector=%llu (%s), alignment=%s, "
                  "alignment_offset=%u, flags=0x%x",
                  (unsigned)i, NameOf(dev.partition_name, sizeof(dev.partition_name)).c_str(),
                  HumanSize(dev.size).c_str(), (unsigned long long)dev.first_logical_sector,
                  HumanSize(dev.first_logical_sector * kSectorSize).c_str(),
                  HumanSize(dev.alignment).c_str(), (unsigned)dev.alignment_offset,
                  (unsigned)dev.flags));
  }

  PrintLine(Str("группы: %u", (unsigned)meta.groups.size()));
  for (size_t i = 0; i < meta.groups.size(); ++i) {
    const auto& grp = meta.groups[i];
    std::string limit = grp.maximum_size == 0 ? "без ограничения" : HumanSize(grp.maximum_size);
    PrintLine(Str("  [%u] %s: максимум %s, flags=0x%x", (unsigned)i,
                  NameOf(grp.name, sizeof(grp.name)).c_str(), limit.c_str(),
                  (unsigned)grp.flags));
  }

  uint64_t total = 0;
  for (size_t i = 0; i < meta.partitions.size(); ++i) total += PartitionSizeBytes(meta, i);
  PrintLine(Str("разделы: %u, суммарный размер %s", (unsigned)meta.partitions.size(),
                HumanSize(total).c_str()));
  for (size_t i = 0; i < meta.partitions.size(); ++i) {
    const auto& part = meta.partitions[i];
    std::string group_name;
    if (part.group_index < meta.groups.size()) {
      group_name = NameOf(meta.groups[part.group_index].name,
                          sizeof(meta.groups[part.group_index].name));
    }
    PrintLine(Str("  %s  [group=%s, attrs=0x%x (%s), размер %s, extents=%u]",
                  NameOf(part.name, sizeof(part.name)).c_str(), group_name.c_str(),
                  (unsigned)part.attributes, AttributesText(part.attributes).c_str(),
                  HumanSize(PartitionSizeBytes(meta, i)).c_str(), (unsigned)part.num_extents));
    uint64_t logical = 0;
    for (uint32_t e = 0; e < part.num_extents; ++e) {
      uint64_t idx = uint64_t(part.first_extent_index) + e;
      if (idx >= meta.extents.size()) break;
      const auto& ext = meta.extents[idx];
      if (ext.target_type == kTargetLinear) {
        PrintLine(Str("    [%llu] linear: LBA %llu (%s) + %llu секторов (%s), устройство %u, "
                      "смещение в разделе %s",
                      (unsigned long long)idx, (unsigned long long)ext.target_data,
                      HumanSize(ext.target_data * kSectorSize).c_str(),
                      (unsigned long long)ext.num_sectors,
                      HumanSize(ext.num_sectors * kSectorSize).c_str(),
                      (unsigned)ext.target_source, HumanSize(logical).c_str()));
      } else {
        PrintLine(Str("    [%llu] %s: %llu секторов (%s), смещение в разделе %s",
                      (unsigned long long)idx, TargetTypeText(ext.target_type).c_str(),
                      (unsigned long long)ext.num_sectors,
                      HumanSize(ext.num_sectors * kSectorSize).c_str(), HumanSize(logical).c_str()));
      }
      logical += ext.num_sectors * kSectorSize;
    }
  }

  std::vector<std::string> problems;
  ValidateMetadata(meta, sup.geometry, device_size, problems);
  if (!problems.empty()) {
    PrintLine("");
    PrintLine("проверки целостности:");
    ReportProblems(problems);
  }
  return 0;
}

int CmdUnpack(const std::vector<std::string>& args) {
  ParsedArgs parsed = ParseArgs(args, {"output", "slot", "only"},
                                {"no-images", "no-check", "suffix", "force", "hash", "help"});
  if (!parsed.error.empty()) {
    PrintErr(parsed.error);
    return 2;
  }
  if (parsed.switches.count("help") != 0 || parsed.positional.empty() ||
      parsed.values.count("output") == 0) {
    PrintLine("superx unpack <super.img> -o <каталог> [--slot N] [--suffix] [--only <разделы>] "
              "[--no-images] [--hash] [--no-check] [--force]");
    return 2;
  }

  const bool check = parsed.switches.count("no-check") == 0;
  const bool no_images = parsed.switches.count("no-images") != 0;
  const bool suffix = parsed.switches.count("suffix") != 0;
  const bool force = parsed.switches.count("force") != 0;
  const bool want_hash = parsed.switches.count("hash") != 0;
  const std::string only_spec =
      parsed.values.count("only") != 0 ? parsed.values["only"] : std::string();

  uint32_t slot = 0;
  std::string err;
  if (!ParseSlotOption(parsed, slot, err)) {
    PrintErr(err);
    return 2;
  }

  const std::string image_path = parsed.positional[0];
  const std::string out_dir = parsed.values["output"];
  const std::string project_path = PathJoin(out_dir, "super.project.txt");

  if (FileExists(project_path) && !force) {
    PrintErr("файл проекта уже существует (используйте --force): " + project_path);
    return 1;
  }

  SuperImage sup;
  if (!OpenSuper(image_path, check, sup, err)) {
    PrintErr(err);
    return 1;
  }

  Meta meta;
  bool checksum_ok = false;
  uint32_t serialized_size = 0;
  if (!LoadMeta(sup, slot, check, meta, checksum_ok, serialized_size, err)) {
    PrintErr(err);
    return 1;
  }

  const uint64_t device_size = DeclaredDeviceSize(sup, meta);
  std::vector<std::string> problems;
  ValidateMetadata(meta, sup.geometry, device_size, problems);
  if (ReportProblems(problems) != 0) {
    PrintErr("разбор прерван: метаданные неконсистентны");
    return 1;
  }

  const std::string parts_dir = PathJoin(out_dir, "partitions");
  if (!MakeDirs(parts_dir)) {
    PrintErr("не удалось создать каталог: " + parts_dir);
    return 1;
  }

  if (!only_spec.empty()) {
    for (const auto& token : SplitPartitionSpec(only_spec)) {
      if (token == "*") continue;
      bool found = false;
      for (const auto& part : meta.partitions) {
        if (NameOf(part.name, sizeof(part.name)) == token) {
          found = true;
          break;
        }
      }
      if (!found) PrintLine("предупреждение: --only: раздел «" + token + "» не найден");
    }
  }

  uint64_t extract_total = 0;
  if (!no_images) {
    for (size_t i = 0; i < meta.partitions.size(); ++i) {
      const std::string name = NameOf(meta.partitions[i].name, sizeof(meta.partitions[i].name));
      if (only_spec.empty() || PartitionSpecMatches(only_spec, name)) {
        extract_total += PartitionSizeBytes(meta, i);
      }
    }
  }
  Progress progress(extract_total);

  Project project;
  project.geometry = sup.geometry;
  project.meta = meta;
  project.base_dir = out_dir;
  project.image.resize(meta.partitions.size());
  project.image_sha.resize(meta.partitions.size());

  PrintLine(Str("слот метаданных: %u, разделов: %u, контейнер: %s", (unsigned)slot,
                (unsigned)meta.partitions.size(),
                sup.source.sparse() ? "Android sparse" : "raw"));

  for (size_t i = 0; i < meta.partitions.size(); ++i) {
    const auto& part = meta.partitions[i];
    const std::string name = NameOf(part.name, sizeof(part.name));
    std::string file_name = name;
    if (suffix && (part.attributes & kAttrSlotSuffixed) != 0 &&
        (name.size() < 2 || (name.substr(name.size() - 2) != "_a" &&
                             name.substr(name.size() - 2) != "_b"))) {
      file_name += SlotSuffix(slot);
    }
    const uint64_t size = PartitionSizeBytes(meta, i);
    const bool selected = only_spec.empty() || PartitionSpecMatches(only_spec, name);

    if (no_images || !selected) {
      project.image[i].clear();
      project.image_sha[i].clear();
      PrintLine(Str("  %s: %s, %s", name.c_str(), HumanSize(size).c_str(),
                    no_images ? "метаданные без образа" : "пропущен (--only)"));
      continue;
    }

    const std::string rel = PathJoin("partitions", file_name + ".img");
    const std::string full = PathJoin(out_dir, rel);
    File out;
    if (!out.Create(full, true, err)) {
      PrintErr(err);
      return 1;
    }
    if (!out.SetSize(size, true, err)) {
      PrintErr(err);
      return 1;
    }

    Sha256 hash;
    Sha256* hash_ptr = want_hash ? &hash : nullptr;
    uint64_t logical = 0;
    for (uint32_t e = 0; e < part.num_extents; ++e) {
      const auto& ext = meta.extents[part.first_extent_index + e];
      const uint64_t bytes = ext.num_sectors * kSectorSize;
      if (ext.target_type == kTargetLinear) {
        if (!CopyAndHash(sup.source, ext.target_data * kSectorSize, out, logical, bytes, hash_ptr,
                         &progress, err)) {
          PrintErr(err);
          return 1;
        }
      } else {
        if (hash_ptr != nullptr) HashZeros(hash, bytes);
        progress.Add(bytes);
      }
      logical += bytes;
    }
    if (!out.Sync(err)) {
      PrintErr(err);
      return 1;
    }
    project.image[i] = rel;
    if (hash_ptr != nullptr) {
      uint8_t digest[32];
      hash.Final(digest);
      project.image_sha[i] = Sha256ToHex(digest);
      PrintLine(Str("  %s: %s, extents=%u, sha256=%s", name.c_str(), HumanSize(size).c_str(),
                    (unsigned)part.num_extents, HashedPrefix(project.image_sha[i]).c_str()));
    } else {
      project.image_sha[i].clear();
      PrintLine(Str("  %s: %s, extents=%u", name.c_str(), HumanSize(size).c_str(),
                    (unsigned)part.num_extents));
    }
  }

  progress.Finish();
  if (!WriteProject(project_path, project, err)) {
    PrintErr(err);
    return 1;
  }
  size_t extracted = 0;
  for (const auto& image : project.image) {
    if (!image.empty()) ++extracted;
  }
  PrintLine("проект: " + project_path);
  PrintLine(Str("готово: %u разделов, извлечено образов: %zu",
                (unsigned)meta.partitions.size(), extracted));
  return 0;
}

int CmdMake(const std::vector<std::string>& args) {
  ParsedArgs parsed =
      ParseArgs(args, {"output", "layout", "device-size", "template"},
                {"sparse", "force", "no-check", "check-images", "no-grow-groups", "save-project",
                 "dry-run", "help"},
                {"rw", "ro"});
  if (!parsed.error.empty()) {
    PrintErr(parsed.error);
    return 2;
  }
  if (parsed.switches.count("help") != 0 || parsed.positional.empty() ||
      parsed.values.count("output") == 0) {
    PrintLine("superx make <проект.txt> -o <super.img> [--layout exact|auto] [--device-size N|auto] "
              "[--sparse] [--template <образ>] [--dry-run] [--force]");
    return 2;
  }

  std::string err;
  const std::string project_path = parsed.positional[0];
  const std::string out_path = parsed.values["output"];
  const bool sparse = parsed.switches.count("sparse") != 0;
  const bool force = parsed.switches.count("force") != 0;
  const bool dry_run = parsed.switches.count("dry-run") != 0;

  std::string layout = "exact";
  auto layout_it = parsed.values.find("layout");
  if (layout_it != parsed.values.end()) layout = ToLower(layout_it->second);
  if (layout != "exact" && layout != "auto") {
    PrintErr("неизвестный режим --layout: " + layout + " (допустимо exact или auto)");
    return 2;
  }

  if (!dry_run && FileExists(out_path) && !force) {
    PrintErr("файл уже существует (используйте --force): " + out_path);
    return 1;
  }

  Project project;
  if (!ReadProject(project_path, project, err)) {
    PrintErr("ошибка чтения проекта: " + err);
    return 1;
  }

  Meta meta = project.meta;
  if (meta.partitions.empty()) {
    PrintLine("предупреждение: в проекте нет ни одного раздела — будет создан только образ "
              "метаданных (super_empty.img)");
  }
  if (meta.block_devices.empty()) {
    PrintErr("в проекте нет блочных устройств");
    return 1;
  }

  std::vector<std::unique_ptr<File>> images(meta.partitions.size());
  std::vector<uint64_t> image_sizes(meta.partitions.size(), 0);
  for (size_t i = 0; i < meta.partitions.size(); ++i) {
    const std::string name = NameOf(meta.partitions[i].name, sizeof(meta.partitions[i].name));
    std::string path = project.ImagePath(i);
    if (path.empty()) {
      PrintErr("для раздела «" + name + "» не указан образ в проекте");
      return 1;
    }
    auto file = std::make_unique<File>();
    if (!file->OpenRead(path, err)) {
      PrintErr("ошибка: " + err);
      return 1;
    }
    image_sizes[i] = file->size();
    if (parsed.switches.count("check-images") != 0 && i < project.image_sha.size() &&
        !project.image_sha[i].empty()) {
      uint8_t digest[32];
      if (!HashFile(*file, digest, err)) {
        PrintErr(err);
        return 1;
      }
      std::string actual = Sha256ToHex(digest);
      if (actual != project.image_sha[i]) {
        PrintLine("предупреждение: образ «" + name +
                  "» изменён относительно распакованного (sha256 не совпадает)");
      }
    }
    images[i] = std::move(file);
  }

  const uint64_t original_device_size = meta.block_devices[0].size;
  uint64_t device_size = 0;
  bool auto_size = false;
  auto size_it = parsed.values.find("device-size");
  if (size_it != parsed.values.end()) {
    const std::string value = ToLower(Trim(size_it->second));
    if (value == "auto") {
      auto_size = true;
    } else if (!ParseU64(value, device_size) || device_size == 0) {
      PrintErr("некорректный --device-size: " + size_it->second);
      return 2;
    }
  } else {
    device_size = meta.block_devices[0].size;
  }

  const uint64_t alignment =
      meta.block_devices[0].alignment != 0 ? meta.block_devices[0].alignment : (1u << 20);

  if (auto_size) {
    const uint64_t meta_end = TotalMetadataSize(project.geometry);
    uint64_t needed = meta_end;
    const uint64_t first_data = meta.block_devices[0].first_logical_sector * kSectorSize;
    if (first_data > needed) needed = first_data;
    if (layout == "auto") {
      uint64_t align_sectors = alignment / kSectorSize;
      if (align_sectors == 0) align_sectors = 1;
      uint64_t cursor = meta.block_devices[0].first_logical_sector;
      if (cursor * kSectorSize < meta_end) cursor = AlignUp(meta_end, alignment) / kSectorSize;
      for (size_t i = 0; i < meta.partitions.size(); ++i) {
        if (image_sizes[i] == 0) {
          PrintErr("пустой образ раздела «" +
                   NameOf(meta.partitions[i].name, sizeof(meta.partitions[i].name)) + "»");
          return 1;
        }
        const uint64_t bytes = AlignUp(image_sizes[i], project.geometry.logical_block_size);
        cursor = AlignUp(cursor, align_sectors);
        cursor += bytes / kSectorSize;
      }
      needed = std::max(needed, cursor * kSectorSize);
    } else {
      for (const auto& ext : meta.extents) {
        if (ext.target_type != kTargetLinear) continue;
        needed = std::max(needed, (ext.target_data + ext.num_sectors) * kSectorSize);
      }
    }
    device_size = AlignUp(needed, alignment);
    if (sparse && device_size % 4096 != 0) device_size = AlignUp(device_size, 4096);
    PrintLine(Str("размер устройства auto: %s (по данным разделов)",
                  HumanSize(device_size).c_str()));
  }
  if (device_size == 0) {
    PrintErr("размер устройства неизвестен: укажите --device-size");
    return 1;
  }
  if (device_size % kSectorSize != 0) {
    PrintErr("размер устройства должен быть кратен 512 байтам");
    return 1;
  }
  meta.block_devices[0].size = device_size;

  if (layout == "exact") {
    for (size_t i = 0; i < meta.partitions.size(); ++i) {
      const std::string name = NameOf(meta.partitions[i].name, sizeof(meta.partitions[i].name));
      const uint64_t expected = PartitionSizeBytes(meta, i);
      if (image_sizes[i] != expected) {
        PrintErr(Str("размер образа «%s» (%llu байт) не совпадает с суммой extents (%llu байт). "
                     "Используйте --layout auto или обновите проект",
                     name.c_str(), (unsigned long long)image_sizes[i],
                     (unsigned long long)expected));
        return 1;
      }
    }
  } else {
    uint64_t align_sectors = alignment / kSectorSize;
    if (align_sectors == 0) align_sectors = 1;
    const uint64_t meta_end = TotalMetadataSize(project.geometry);
    uint64_t cursor = meta.block_devices[0].first_logical_sector;
    if (cursor * kSectorSize < meta_end) cursor = AlignUp(meta_end, alignment) / kSectorSize;
    meta.block_devices[0].first_logical_sector = cursor;

    meta.extents.clear();
    for (size_t i = 0; i < meta.partitions.size(); ++i) {
      if (image_sizes[i] == 0) {
        PrintErr("пустой образ раздела «" +
                 NameOf(meta.partitions[i].name, sizeof(meta.partitions[i].name)) + "»");
        return 1;
      }
      uint64_t bytes = AlignUp(image_sizes[i], project.geometry.logical_block_size);
      cursor = AlignUp(cursor, align_sectors);
      LpExtentRaw ext{};
      ext.num_sectors = bytes / kSectorSize;
      ext.target_type = kTargetLinear;
      ext.target_data = cursor;
      ext.target_source = 0;
      meta.partitions[i].first_extent_index = (uint32_t)meta.extents.size();
      meta.partitions[i].num_extents = 1;
      meta.extents.push_back(ext);
      cursor += ext.num_sectors;
    }
    const uint64_t needed = cursor * kSectorSize;
    if (needed > device_size) {
      PrintErr(Str("разделы не помещаются в устройство: нужно %s, доступно %s",
                   HumanSize(needed).c_str(), HumanSize(device_size).c_str()));
      return 1;
    }
    PrintLine(Str("раскладка auto: разделы упакованы с выравниванием %s",
                  HumanSize(alignment).c_str()));
  }

  bool groups_changed = false;
  if (parsed.switches.count("no-grow-groups") == 0) {
    for (size_t g = 0; g < meta.groups.size(); ++g) {
      if (meta.groups[g].maximum_size == 0) continue;
      uint64_t used = 0;
      for (size_t i = 0; i < meta.partitions.size(); ++i) {
        if (meta.partitions[i].group_index == g) used += PartitionSizeBytes(meta, i);
      }
      if (used <= meta.groups[g].maximum_size) continue;

      const std::string group_name = NameOf(meta.groups[g].name, sizeof(meta.groups[g].name));
      if (used > device_size) {
        PrintErr(Str("группа «%s» требует %s, а весь super — %s: места физически не хватает",
                     group_name.c_str(), HumanSize(used).c_str(),
                     HumanSize(device_size).c_str()));
        return 1;
      }
      uint64_t new_max = AlignUp(used, project.geometry.logical_block_size);
      if (new_max > device_size) new_max = used;
      PrintLine(Str("группа «%s»: maximum_size %s → %s (под размер разделов, место в super есть)",
                    group_name.c_str(), HumanSize(meta.groups[g].maximum_size).c_str(),
                    HumanSize(new_max).c_str()));
      meta.groups[g].maximum_size = new_max;
      groups_changed = true;
    }
  }

  const bool want_rw = parsed.switches.count("rw") != 0 || parsed.values.count("rw") != 0;
  const bool want_ro = parsed.switches.count("ro") != 0 || parsed.values.count("ro") != 0;
  if (want_rw || want_ro) {
    const std::string rw_spec =
        parsed.values.count("rw") != 0 ? parsed.values["rw"] : std::string();
    const std::string ro_spec =
        parsed.values.count("ro") != 0 ? parsed.values["ro"] : std::string();

    size_t cleared = 0;
    size_t set = 0;
    for (auto& part : meta.partitions) {
      const std::string name = NameOf(part.name, sizeof(part.name));
      if (want_rw && PartitionSpecMatches(rw_spec, name) &&
          (part.attributes & kAttrReadonly) != 0) {
        part.attributes &= ~uint32_t(kAttrReadonly);
        ++cleared;
      }
      if (want_ro && PartitionSpecMatches(ro_spec, name) &&
          (part.attributes & kAttrReadonly) == 0) {
        part.attributes |= kAttrReadonly;
        ++set;
      }
    }

    auto check_names = [&meta](const std::string& spec, const char* option) -> bool {
      bool unknown = false;
      for (const auto& token : SplitPartitionSpec(spec)) {
        if (token == "*") continue;
        bool found = false;
        for (const auto& part : meta.partitions) {
          if (NameOf(part.name, sizeof(part.name)) == token) {
            found = true;
            break;
          }
        }
        if (!found) {
          PrintLine(Str("предупреждение: --%s: раздел «%s» не найден", option, token.c_str()));
          unknown = true;
        }
      }
      return unknown;
    };
    bool unknown_names = false;
    if (want_rw && !rw_spec.empty()) unknown_names |= check_names(rw_spec, "rw");
    if (want_ro && !ro_spec.empty()) unknown_names |= check_names(ro_spec, "ro");

    if (cleared != 0) PrintLine(Str("снят атрибут readonly: %zu", cleared));
    if (set != 0) PrintLine(Str("установлен атрибут readonly: %zu", set));
    if (cleared == 0 && set == 0 && !unknown_names) {
      PrintLine("атрибуты readonly уже в нужном состоянии");
    }
  }

  std::vector<std::string> problems;
  ValidateMetadata(meta, project.geometry, device_size, problems);
  if (ReportProblems(problems) != 0) {
    PrintErr("сборка прервана: метаданные неконсистентны");
    return 1;
  }

  if (meta.minor_version < 2) {
    bool dropped = meta.flags != 0;
    for (const auto& part : meta.partitions) {
      if ((part.attributes & ~kAttrMaskV0) != 0) dropped = true;
    }
    if (dropped) {
      PrintLine("предупреждение: метаданные версии 10.0 не поддерживают flags заголовка и "
                "атрибуты UPDATED/DISABLED — эти биты будут сброшены");
    }
  }

  std::vector<uint8_t> serialized;
  if (!SerializeMetadata(meta, serialized, err)) {
    PrintErr(err);
    return 1;
  }
  if (serialized.size() > project.geometry.metadata_max_size) {
    PrintErr(Str("метаданные занимают %llu байт при metadata_max_size=%u: увеличьте "
                 "metadata_max_size",
                 (unsigned long long)serialized.size(),
                 (unsigned)project.geometry.metadata_max_size));
    return 1;
  }

  if (dry_run) {
    uint64_t high = TotalMetadataSize(project.geometry);
    for (const auto& ext : meta.extents) {
      if (ext.target_type != kTargetLinear) continue;
      high = std::max(high, (ext.target_data + ext.num_sectors) * kSectorSize);
    }
    PrintLine("сухой прогон: образ не записывается");
    PrintLine(Str("  размер устройства: %s", HumanSize(device_size).c_str()));
    PrintLine(Str("  first_data: %s",
                  HumanSize(meta.block_devices[0].first_logical_sector * kSectorSize).c_str()));
    PrintLine(Str("  метаданные: %llu байт", (unsigned long long)serialized.size()));
    PrintLine(Str("  данные заканчиваются на %s", HumanSize(high).c_str()));
    for (size_t i = 0; i < meta.partitions.size(); ++i) {
      const std::string name = NameOf(meta.partitions[i].name, sizeof(meta.partitions[i].name));
      PrintLine(Str("  %s: %s, extents=%u", name.c_str(),
                    HumanSize(PartitionSizeBytes(meta, i)).c_str(),
                    (unsigned)meta.partitions[i].num_extents));
    }
    return 0;
  }

  const std::vector<Segment> segments = BuildSegments(meta);

  bool use_template = false;
  std::string template_path;
  auto template_it = parsed.values.find("template");
  if (template_it != parsed.values.end()) {
    if (sparse) {
      PrintErr("--template несовместим с --sparse");
      return 2;
    }
    template_path = template_it->second;
    use_template = true;
  }

  if (sparse && (device_size % 4096) != 0) {
    PrintErr("для --sparse размер устройства должен быть кратен 4096: укажите --device-size");
    return 1;
  }

  std::vector<uint8_t> header_bytes;
  if (!BuildHeaderRegion(project.geometry, meta, header_bytes, err)) {
    PrintErr(err);
    return 1;
  }

  if (sparse) {
    auto read = [&header_bytes, &segments, &images](uint64_t offset, void* buf, size_t len,
                                                    std::string& read_err) -> bool {
      std::memset(buf, 0, len);
      if (offset < header_bytes.size()) {
        size_t take = (size_t)std::min<uint64_t>(len, header_bytes.size() - offset);
        std::memcpy(buf, header_bytes.data() + offset, take);
        if (take == len) return true;
        return ReadFromSegments(segments, images, offset + take,
                                static_cast<uint8_t*>(buf) + take, len - take, read_err);
      }
      return ReadFromSegments(segments, images, offset, buf, len, read_err);
    };
    if (!WriteSparseImage(out_path, device_size, 4096, read, err)) {
      PrintErr(err);
      return 1;
    }
  } else {
    File out;
    if (!out.Create(out_path, true, err)) {
      PrintErr(err);
      return 1;
    }
    if (!out.SetSize(device_size, true, err)) {
      PrintErr(err);
      return 1;
    }
    if (use_template) {
      Source tpl;
      if (!tpl.Open(template_path, err)) {
        PrintErr(err);
        return 1;
      }
      const uint64_t len = std::min<uint64_t>(tpl.size(), device_size);
      if (!CopyRange(tpl, 0, out, 0, len, err)) {
        PrintErr(err);
        return 1;
      }
    }
    if (!out.WriteAt(0, header_bytes.data(), header_bytes.size(), err)) {
      PrintErr(err);
      return 1;
    }
    uint64_t data_total = 0;
    for (const auto& seg : segments) data_total += seg.length;
    Progress progress(data_total);
    if (!WriteRawSegments(segments, images, out, &progress, err)) {
      PrintErr(err);
      return 1;
    }
    progress.Finish();
    uint64_t high = 0;
    for (const auto& seg : segments) high = std::max(high, seg.start + seg.length);
    if (high > device_size) {
      PrintErr(Str("данные разделов выходят за пределы устройства (%s > %s)",
                   HumanSize(high).c_str(), HumanSize(device_size).c_str()));
      return 1;
    }
    if (!out.Sync(err)) {
      PrintErr(err);
      return 1;
    }
    out.Close();
  }

  SuperImage check_image;
  Meta check_meta;
  bool checksum_ok = false;
  uint32_t used = 0;
  if (!OpenSuper(out_path, true, check_image, err) ||
      !LoadMeta(check_image, 0, true, check_meta, checksum_ok, used, err)) {
    PrintErr("образ записан, но самопроверка не прошла: " + err);
    return 1;
  }

  const bool save_project = parsed.switches.count("save-project") != 0;
  const bool device_changed = device_size != original_device_size;
  if (groups_changed || device_changed || save_project) {
    project.meta = meta;
    std::string save_err;
    if (WriteProject(project_path, project, save_err)) {
      PrintLine(save_project ? "проект обновлён (раскладка сохранена): " + project_path
                             : "проект обновлён: " + project_path);
    } else {
      PrintLine("предупреждение: не удалось обновить проект: " + save_err);
    }
  }

  PrintLine("образ: " + out_path);
  PrintLine(Str("  размер %s (%s), контейнер %s",
                HumanSize(device_size).c_str(), HumanSize(check_image.source.physical_size()).c_str(),
                sparse ? "Android sparse" : "raw"));
  PrintLine(Str("  метаданные: %llu байт, слоты=%u, контрольные суммы %s",
                (unsigned long long)used, (unsigned)project.geometry.metadata_slot_count,
                checksum_ok ? "OK" : "НЕ СОВПАЛИ"));
  PrintLine(Str("  разделов: %u, раскладка: %s", (unsigned)meta.partitions.size(),
                layout.c_str()));
  return 0;
}

namespace {

bool CompareGeometry(const Geometry& a, const Geometry& b, std::vector<std::string>& diffs) {
  bool same = true;
  auto check_field = [&](const char* name, uint64_t va, uint64_t vb) {
    if (va != vb) {
      diffs.push_back(Str("%s: %llu против %llu", name, (unsigned long long)va,
                          (unsigned long long)vb));
      same = false;
    }
  };
  check_field("metadata_max_size", a.metadata_max_size, b.metadata_max_size);
  check_field("metadata_slot_count", a.metadata_slot_count, b.metadata_slot_count);
  check_field("logical_block_size", a.logical_block_size, b.logical_block_size);
  return same;
}

bool CompareMetadata(const Meta& a, const Meta& b, std::vector<std::string>& diffs) {
  bool same = true;
  auto diff = [&](const std::string& text) {
    diffs.push_back(text);
    same = false;
  };

  if (a.minor_version != b.minor_version) {
    diff(Str("версия метаданных: 10.%u против 10.%u", (unsigned)a.minor_version,
             (unsigned)b.minor_version));
  }
  if (a.flags != b.flags) {
    diff(Str("flags заголовка: 0x%x против 0x%x", (unsigned)a.flags, (unsigned)b.flags));
  }
  if (a.block_devices.size() != b.block_devices.size()) {
    diff(Str("block devices: %llu против %llu", (unsigned long long)a.block_devices.size(),
             (unsigned long long)b.block_devices.size()));
  } else {
    for (size_t i = 0; i < a.block_devices.size(); ++i) {
      const auto& x = a.block_devices[i];
      const auto& y = b.block_devices[i];
      if (NameOf(x.partition_name, sizeof(x.partition_name)) !=
          NameOf(y.partition_name, sizeof(y.partition_name))) {
        diff(Str("blockdev[%llu].partition_name: %s против %s", (unsigned long long)i,
                 NameOf(x.partition_name, sizeof(x.partition_name)).c_str(),
                 NameOf(y.partition_name, sizeof(y.partition_name)).c_str()));
      }
      if (x.size != y.size) {
        diff(Str("blockdev[%llu].size: %llu против %llu", (unsigned long long)i,
                 (unsigned long long)x.size, (unsigned long long)y.size));
      }
      if (x.first_logical_sector != y.first_logical_sector) {
        diff(Str("blockdev[%llu].first_logical_sector: %llu против %llu", (unsigned long long)i,
                 (unsigned long long)x.first_logical_sector,
                 (unsigned long long)y.first_logical_sector));
      }
      if (x.alignment != y.alignment) {
        diff(Str("blockdev[%llu].alignment: %u против %u", (unsigned long long)i,
                 (unsigned)x.alignment, (unsigned)y.alignment));
      }
      if (x.alignment_offset != y.alignment_offset) {
        diff(Str("blockdev[%llu].alignment_offset: %u против %u", (unsigned long long)i,
                 (unsigned)x.alignment_offset, (unsigned)y.alignment_offset));
      }
      if (x.flags != y.flags) {
        diff(Str("blockdev[%llu].flags: 0x%x против 0x%x", (unsigned long long)i,
                 (unsigned)x.flags, (unsigned)y.flags));
      }
    }
  }

  if (a.groups.size() != b.groups.size()) {
    diff(Str("группы: %llu против %llu", (unsigned long long)a.groups.size(),
             (unsigned long long)b.groups.size()));
  } else {
    for (size_t i = 0; i < a.groups.size(); ++i) {
      if (NameOf(a.groups[i].name, sizeof(a.groups[i].name)) !=
          NameOf(b.groups[i].name, sizeof(b.groups[i].name))) {
        diff(Str("группа[%llu]: «%s» против «%s»", (unsigned long long)i,
                 NameOf(a.groups[i].name, sizeof(a.groups[i].name)).c_str(),
                 NameOf(b.groups[i].name, sizeof(b.groups[i].name)).c_str()));
      }
      if (a.groups[i].maximum_size != b.groups[i].maximum_size) {
        diff(Str("группа[%llu].maximum_size: %llu против %llu", (unsigned long long)i,
                 (unsigned long long)a.groups[i].maximum_size,
                 (unsigned long long)b.groups[i].maximum_size));
      }
      if (a.groups[i].flags != b.groups[i].flags) {
        diff(Str("группа[%llu].flags: 0x%x против 0x%x", (unsigned long long)i,
                 (unsigned)a.groups[i].flags, (unsigned)b.groups[i].flags));
      }
    }
  }

  if (a.partitions.size() != b.partitions.size()) {
    diff(Str("разделы: %llu против %llu", (unsigned long long)a.partitions.size(),
             (unsigned long long)b.partitions.size()));
  } else {
    for (size_t i = 0; i < a.partitions.size(); ++i) {
      const auto& x = a.partitions[i];
      const auto& y = b.partitions[i];
      std::string xname = NameOf(x.name, sizeof(x.name));
      std::string yname = NameOf(y.name, sizeof(y.name));
      if (xname != yname) {
        diff(Str("раздел[%llu]: «%s» против «%s»", (unsigned long long)i, xname.c_str(),
                 yname.c_str()));
        continue;
      }
      if (x.attributes != y.attributes) {
        diff(Str("раздел «%s».attributes: 0x%x против 0x%x", xname.c_str(),
                 (unsigned)x.attributes, (unsigned)y.attributes));
      }
      std::string xgroup = x.group_index < a.groups.size()
                               ? NameOf(a.groups[x.group_index].name,
                                        sizeof(a.groups[x.group_index].name))
                               : std::string("?");
      std::string ygroup = y.group_index < b.groups.size()
                               ? NameOf(b.groups[y.group_index].name,
                                        sizeof(b.groups[y.group_index].name))
                               : std::string("?");
      if (xgroup != ygroup) {
        diff(Str("раздел «%s»: группа %s против %s", xname.c_str(), xgroup.c_str(),
                 ygroup.c_str()));
      }
      if (x.num_extents != y.num_extents) {
        diff(Str("раздел «%s»: extents %u против %u", xname.c_str(), (unsigned)x.num_extents,
                 (unsigned)y.num_extents));
      }
    }
  }

  if (a.extents.size() != b.extents.size()) {
    diff(Str("extents: %llu против %llu", (unsigned long long)a.extents.size(),
             (unsigned long long)b.extents.size()));
  } else {
    for (size_t i = 0; i < a.extents.size(); ++i) {
      const auto& x = a.extents[i];
      const auto& y = b.extents[i];
      if (x.target_type != y.target_type || x.num_sectors != y.num_sectors ||
          x.target_data != y.target_data || x.target_source != y.target_source) {
        diff(Str("extent[%llu]: %s/%llu/@%llu/%u против %s/%llu/@%llu/%u",
                 (unsigned long long)i, TargetTypeText(x.target_type).c_str(),
                 (unsigned long long)x.num_sectors, (unsigned long long)x.target_data,
                 (unsigned)x.target_source, TargetTypeText(y.target_type).c_str(),
                 (unsigned long long)y.num_sectors, (unsigned long long)y.target_data,
                 (unsigned)y.target_source));
      }
    }
  }
  return same;
}

}  // namespace

int CmdVerify(const std::vector<std::string>& args) {
  ParsedArgs parsed =
      ParseArgs(args, {"project", "against", "slot"}, {"no-check", "help"});
  if (!parsed.error.empty()) {
    PrintErr(parsed.error);
    return 2;
  }
  if (parsed.switches.count("help") != 0 || parsed.positional.empty()) {
    PrintLine("superx verify <super.img> [--project <проект.txt>] [--against <образ>] [--slot N]");
    return 2;
  }

  const bool check = parsed.switches.count("no-check") == 0;
  uint32_t slot = 0;
  std::string err;
  if (!ParseSlotOption(parsed, slot, err)) {
    PrintErr(err);
    return 2;
  }

  SuperImage sup;
  if (!OpenSuper(parsed.positional[0], check, sup, err)) {
    PrintErr(err);
    return 1;
  }
  Meta meta;
  bool checksum_ok = false;
  uint32_t serialized_size = 0;
  if (!LoadMeta(sup, slot, check, meta, checksum_ok, serialized_size, err)) {
    PrintErr(err);
    return 1;
  }

  int failures = 0;
  PrintLine("образ: " + parsed.positional[0]);
  PrintLine(Str("  геометрия: контрольная сумма %s",
                sup.geometry_checksum_ok ? "OK" : "НЕ СОВПАЛА"));
  PrintLine(Str("  метаданные слота %u: контрольные суммы %s, размер %llu байт", (unsigned)slot,
                checksum_ok ? "OK" : "НЕ СОВПАЛИ", (unsigned long long)serialized_size));
  if (!checksum_ok) ++failures;

  const uint64_t device_size = DeclaredDeviceSize(sup, meta);
  std::vector<std::string> problems;
  ValidateMetadata(meta, sup.geometry, device_size, problems);
  for (const auto& p : problems) {
    PrintLine("  " + p);
    if (StartsWith(p, "ошибка")) ++failures;
  }

  auto project_it = parsed.values.find("project");
  if (project_it != parsed.values.end()) {
    Project project;
    if (!ReadProject(project_it->second, project, err)) {
      PrintErr("ошибка чтения проекта: " + err);
      return 1;
    }
    std::vector<std::string> diffs;
    bool same_geometry = CompareGeometry(project.geometry, sup.geometry, diffs);
    bool same_meta = CompareMetadata(project.meta, meta, diffs);
    if (!diffs.empty()) {
      PrintLine("  различия с проектом:");
      for (const auto& d : diffs) PrintLine("    " + d);
    }
    if (same_geometry && same_meta) {
      PrintLine("  геометрия и метаданные совпадают с проектом");
    } else {
      ++failures;
    }

    PrintLine("  данные разделов:");
    size_t hashed = 0;
    for (size_t i = 0; i < meta.partitions.size() && i < project.image_sha.size(); ++i) {
      const std::string name = NameOf(meta.partitions[i].name, sizeof(meta.partitions[i].name));
      if (project.image_sha[i].empty()) continue;
      ++hashed;
      Sha256 hash;
      const auto& part = meta.partitions[i];
      for (uint32_t e = 0; e < part.num_extents; ++e) {
        const auto& ext = meta.extents[part.first_extent_index + e];
        const uint64_t bytes = ext.num_sectors * kSectorSize;
        if (ext.target_type != kTargetLinear) {
          HashZeros(hash, bytes);
          continue;
        }
        std::vector<uint8_t> buf(kCopyBuffer);
        uint64_t remaining = bytes;
        uint64_t offset = ext.target_data * kSectorSize;
        while (remaining > 0) {
          size_t take = (size_t)std::min<uint64_t>(remaining, buf.size());
          if (!sup.source.ReadAt(offset, buf.data(), take, err)) {
            PrintErr(err);
            return 1;
          }
          hash.Update(buf.data(), take);
          offset += take;
          remaining -= take;
        }
      }
      uint8_t digest[32];
      hash.Final(digest);
      std::string actual = Sha256ToHex(digest);
      if (actual == project.image_sha[i]) {
        PrintLine("    " + name + ": совпадает");
      } else {
        PrintLine("    " + name + ": НЕ СОВПАДАЕТ (" + HashedPrefix(actual) + " против " +
                  HashedPrefix(project.image_sha[i]) + ")");
        ++failures;
      }
    }
    if (hashed == 0) {
      PrintLine("    хеши разделов в проекте не записаны — данные не сверялись "
                "(unpack --hash или superx refresh)");
    }
  }

  auto against_it = parsed.values.find("against");
  if (against_it != parsed.values.end()) {
    SuperImage other;
    if (!OpenSuper(against_it->second, check, other, err)) {
      PrintErr(err);
      return 1;
    }
    const uint64_t limit = std::max(sup.source.size(), other.source.size());
    std::vector<uint8_t> a(kCopyBuffer), b(kCopyBuffer);
    uint64_t offset = 0;
    uint64_t mismatched = 0;
    while (offset < limit) {
      size_t take = (size_t)std::min<uint64_t>(limit - offset, kCopyBuffer);
      if (!sup.source.ReadAt(offset, a.data(), take, err) ||
          !other.source.ReadAt(offset, b.data(), take, err)) {
        PrintErr(err);
        return 1;
      }
      if (std::memcmp(a.data(), b.data(), take) != 0) {
        for (size_t i = 0; i < take; ++i) {
          if (a[i] != b[i]) {
            PrintLine(Str("  побайтовое расхождение по смещению %llu (0x%llx)",
                          (unsigned long long)(offset + i),
                          (unsigned long long)(offset + i)));
            break;
          }
        }
        ++mismatched;
        break;
      }
      offset += take;
    }
    if (mismatched == 0) {
      PrintLine("  побайтовое сравнение: образы идентичны (" + HumanSize(limit) + ")");
    } else {
      ++failures;
    }
  }

  if (failures == 0) {
    PrintLine("результат: OK");
    return 0;
  }
  PrintLine(Str("результат: найдено проблем: %d", failures));
  return 3;
}

int CmdRefresh(const std::vector<std::string>& args) {
  ParsedArgs parsed = ParseArgs(args, {}, {"help"});
  if (!parsed.error.empty()) {
    PrintErr(parsed.error);
    return 2;
  }
  if (parsed.switches.count("help") != 0 || parsed.positional.empty()) {
    PrintLine("superx refresh <проект.txt> — пересчитать sha256 образов разделов");
    return 2;
  }

  const std::string project_path = parsed.positional[0];
  Project project;
  std::string err;
  if (!ReadProject(project_path, project, err)) {
    PrintErr("ошибка чтения проекта: " + err);
    return 1;
  }

  PrintLine("проект: " + project_path);
  size_t updated = 0;
  size_t same = 0;
  size_t skipped = 0;
  for (size_t i = 0; i < project.meta.partitions.size(); ++i) {
    const std::string name =
        NameOf(project.meta.partitions[i].name, sizeof(project.meta.partitions[i].name));
    const uint64_t expected = PartitionSizeBytes(project.meta, i);
    const std::string path = project.ImagePath(i);
    if (path.empty()) {
      PrintLine("  " + name + ": пропущен (образ не указан)");
      ++skipped;
      continue;
    }

    File img;
    if (!img.OpenRead(path, err)) {
      PrintErr("  " + name + ": " + err);
      return 1;
    }
    if (img.size() != expected) {
      PrintLine(Str("  %s: предупреждение: файл %s, а сумма extents %s — хеш считается по "
                    "первым %s",
                    name.c_str(), HumanSize(img.size()).c_str(), HumanSize(expected).c_str(),
                    HumanSize(expected).c_str()));
    }

    uint8_t digest[32];
    if (!HashPartitionImage(img, project.meta, i, digest, err)) {
      PrintErr("  " + name + ": " + err);
      return 1;
    }
    const std::string hex = Sha256ToHex(digest);
    const std::string old =
        i < project.image_sha.size() ? project.image_sha[i] : std::string();
    project.image_sha[i] = hex;
    if (old == hex) {
      ++same;
      PrintLine(Str("  %s: %s (без изменений)", name.c_str(), HashedPrefix(hex).c_str()));
    } else {
      ++updated;
      PrintLine(Str("  %s: %s (обновлён)", name.c_str(), HashedPrefix(hex).c_str()));
    }
  }

  if (!WriteProject(project_path, project, err)) {
    PrintErr(err);
    return 1;
  }
  PrintLine(Str("обновлено: %zu, без изменений: %zu, пропущено: %zu", updated, same, skipped));
  return 0;
}

int CmdExtract(const std::vector<std::string>& args) {
  ParsedArgs parsed = ParseArgs(args, {"output", "slot"}, {"force", "no-check", "help"});
  if (!parsed.error.empty()) {
    PrintErr(parsed.error);
    return 2;
  }
  if (parsed.switches.count("help") != 0 || parsed.positional.size() < 2 ||
      parsed.values.count("output") == 0) {
    PrintLine("superx extract <super.img> <раздел> -o <файл> [--slot N] [--force] [--no-check]");
    return 2;
  }

  const bool check = parsed.switches.count("no-check") == 0;
  const std::string image_path = parsed.positional[0];
  const std::string name = parsed.positional[1];
  const std::string out_path = parsed.values["output"];

  uint32_t slot = 0;
  std::string err;
  if (!ParseSlotOption(parsed, slot, err)) {
    PrintErr(err);
    return 2;
  }

  SuperImage sup;
  if (!OpenSuper(image_path, check, sup, err)) {
    PrintErr(err);
    return 1;
  }

  Meta meta;
  bool checksum_ok = false;
  uint32_t serialized_size = 0;
  if (!LoadMeta(sup, slot, check, meta, checksum_ok, serialized_size, err)) {
    PrintErr(err);
    return 1;
  }

  size_t index = meta.partitions.size();
  for (size_t i = 0; i < meta.partitions.size(); ++i) {
    if (NameOf(meta.partitions[i].name, sizeof(meta.partitions[i].name)) == name) {
      index = i;
      break;
    }
  }
  if (index == meta.partitions.size()) {
    PrintErr("раздел не найден: " + name);
    return 1;
  }
  if (SamePath(out_path, image_path)) {
    PrintErr("выходной файл совпадает с образом: " + out_path);
    return 1;
  }
  if (FileExists(out_path) && parsed.switches.count("force") == 0) {
    PrintErr("файл уже существует (используйте --force): " + out_path);
    return 1;
  }

  const auto& part = meta.partitions[index];
  const uint64_t size = PartitionSizeBytes(meta, index);
  File out;
  if (!out.Create(out_path, true, err)) {
    PrintErr(err);
    return 1;
  }
  if (!out.SetSize(size, true, err)) {
    PrintErr(err);
    return 1;
  }

  Progress progress(size);
  uint64_t logical = 0;
  for (uint32_t e = 0; e < part.num_extents; ++e) {
    const auto& ext = meta.extents[part.first_extent_index + e];
    const uint64_t bytes = ext.num_sectors * kSectorSize;
    if (ext.target_type == kTargetLinear) {
      if (!CopyAndHash(sup.source, ext.target_data * kSectorSize, out, logical, bytes, nullptr,
                       &progress, err)) {
        PrintErr(err);
        return 1;
      }
    } else {
      if (!WriteZeros(out, logical, bytes, err)) {
        PrintErr(err);
        return 1;
      }
      progress.Add(bytes);
    }
    logical += bytes;
  }
  progress.Finish();
  if (!out.Sync(err)) {
    PrintErr(err);
    return 1;
  }
  out.Close();

  PrintLine(Str("%s: %s, extents=%u", name.c_str(), HumanSize(size).c_str(),
                (unsigned)part.num_extents));
  PrintLine("файл: " + out_path);
  return 0;
}

int CmdDoctor(const std::vector<std::string>& args) {
  ParsedArgs parsed = ParseArgs(args, {}, {"help"});
  if (!parsed.error.empty()) {
    PrintErr(parsed.error);
    return 2;
  }
  if (parsed.switches.count("help") != 0) {
    PrintLine("superx doctor [<путь>] — проверка окружения");
    return 0;
  }

  const std::string target = parsed.positional.empty() ? std::string(".") : parsed.positional[0];
  const std::string dir = FileExists(target) ? DirName(target) : target;

  int warnings = 0;
  PrintLine("superx " + std::string(kVersion));
  PrintLine(Str("  сборка: %s", sizeof(void*) == 8 ? "x64" : "x86"));
  const UINT cp = GetConsoleOutputCP();
  if (cp == CP_UTF8) {
    PrintLine("  консоль: UTF-8 (65001)");
  } else {
    PrintLine(Str("  консоль: кодовая страница %u, вывод идёт через консольный API",
                  (unsigned)cp));
  }
  PrintLine("  каталог: " + (dir.empty() ? std::string(".") : dir));

  std::string fs;
  uint64_t free_bytes = 0;
  uint64_t total_bytes = 0;
  std::string err;
  if (!GetVolumeInfo(dir.empty() ? "." : dir, fs, free_bytes, total_bytes, err)) {
    PrintErr(err);
    return 1;
  }
  PrintLine("  файловая система: " + fs);
  PrintLine(Str("  свободно: %s из %s", HumanSize(free_bytes).c_str(),
                HumanSize(total_bytes).c_str()));
  const std::string fs_lower = ToLower(fs);
  if (fs_lower == "fat32" || fs_lower == "fat") {
    PrintLine("  предупреждение: FAT32 — файл больше 4 ГБ создать нельзя");
    ++warnings;
  }
  if (free_bytes < (uint64_t(1) << 30)) {
    PrintLine("  предупреждение: свободно меньше 1 ГиБ");
    ++warnings;
  }
  PrintLine(warnings == 0 ? "результат: OK" : Str("результат: предупреждений %d", warnings));
  return 0;
}

namespace {

bool SplitNumericSuffix(const std::string& name, std::string& base, uint32_t& index) {
  const size_t dot = name.find_last_of('.');
  if (dot == std::string::npos || dot == 0 || dot + 1 >= name.size()) return false;
  const std::string digits = name.substr(dot + 1);
  for (char c : digits) {
    if (c < '0' || c > '9') return false;
  }
  if (!ParseU32(digits, index)) return false;
  base = name.substr(0, dot);
  return true;
}

std::string PartsManifestPath(const std::string& image_path) { return image_path + ".parts.txt"; }

bool WritePartsManifest(const std::string& path, const std::vector<uint64_t>& sizes,
                        std::string& err) {
  std::string text = "# superx: размеры частей образа, байты\nsuperx-parts 1\n";
  for (uint64_t size : sizes) text += Str("%llu\n", (unsigned long long)size);
  return WriteWholeFile(path, text, err);
}

bool ReadPartsManifest(const std::string& path, std::vector<uint64_t>& sizes, std::string& err) {
  bool ok = false;
  std::vector<uint8_t> raw = ReadWholeFile(path, ok, err);
  if (!ok) return false;
  std::string text(raw.begin(), raw.end());
  if (text.size() >= 3 && (uint8_t)text[0] == 0xEF && (uint8_t)text[1] == 0xBB &&
      (uint8_t)text[2] == 0xBF) {
    text.erase(0, 3);
  }
  size_t pos = 0;
  while (pos <= text.size()) {
    const size_t nl = text.find('\n', pos);
    const std::string line =
        Trim((nl == std::string::npos) ? text.substr(pos) : text.substr(pos, nl - pos));
    pos = (nl == std::string::npos) ? text.size() + 1 : nl + 1;
    if (line.empty() || line[0] == '#' || StartsWith(line, "superx-parts")) continue;
    uint64_t value = 0;
    if (!ParseSize(line, value) || value == 0) {
      err = "некорректный размер части в манифесте: " + line;
      return false;
    }
    sizes.push_back(value);
  }
  if (sizes.empty()) {
    err = "манифест частей пуст: " + path;
    return false;
  }
  return true;
}

uint64_t SumSizes(const std::vector<uint64_t>& sizes) {
  uint64_t total = 0;
  for (uint64_t size : sizes) total += size;
  return total;
}

bool SamePath(const std::string& a, const std::string& b) {
  return ToLower(NormalizePath(a)) == ToLower(NormalizePath(b));
}

}  // namespace

int CmdJoin(const std::vector<std::string>& args) {
  ParsedArgs parsed = ParseArgs(args, {"output", "manifest"}, {"force", "no-manifest", "help"});
  if (!parsed.error.empty()) {
    PrintErr(parsed.error);
    return 2;
  }
  if (parsed.switches.count("help") != 0 || parsed.positional.empty() ||
      parsed.values.count("output") == 0) {
    PrintLine("superx join <часть.0> [<часть.1> ...] -o <образ> [--manifest <файл>] "
              "[--no-manifest] [--force]");
    return 2;
  }

  struct Part {
    uint32_t index;
    std::string path;
  };
  std::vector<Part> parts;
  const std::string out_path = parsed.values["output"];

  if (parsed.positional.size() == 1) {
    const std::string first = parsed.positional[0];
    const std::string dir = DirName(first);
    std::string base;
    uint32_t index = 0;
    if (!SplitNumericSuffix(BaseName(first), base, index)) {
      PrintErr("имя части должно оканчиваться номером: super.img.0, super.img.1, ...");
      return 2;
    }
    for (const std::string& name : ListDirectory(dir)) {
      std::string candidate_base;
      uint32_t candidate_index = 0;
      if (!SplitNumericSuffix(name, candidate_base, candidate_index)) continue;
      if (candidate_base != base) continue;
      parts.push_back({candidate_index, PathJoin(dir, name)});
    }
    if (parts.empty()) {
      PrintErr("рядом не найдено ни одной части вида " + base + ".N");
      return 1;
    }
  } else {
    for (const std::string& path : parsed.positional) {
      std::string base;
      uint32_t index = 0;
      if (!SplitNumericSuffix(BaseName(path), base, index)) {
        PrintErr("имя части должно оканчиваться номером: " + path);
        return 2;
      }
      parts.push_back({index, path});
    }
  }

  std::sort(parts.begin(), parts.end(),
            [](const Part& a, const Part& b) { return a.index < b.index; });
  for (size_t i = 1; i < parts.size(); ++i) {
    if (parts[i].index == parts[i - 1].index) {
      PrintErr(Str("часть .%u указана дважды", (unsigned)parts[i].index));
      return 2;
    }
    if (parts[i].index != parts[i - 1].index + 1) {
      PrintErr(Str("нумерация частей не непрерывна: после .%u идёт .%u",
                   (unsigned)parts[i - 1].index, (unsigned)parts[i].index));
      return 1;
    }
  }
  if (parts.front().index != 0) {
    PrintLine(Str("предупреждение: нумерация начинается с .%u", (unsigned)parts.front().index));
  }

  std::string err;
  std::vector<uint64_t> sizes;
  sizes.reserve(parts.size());
  uint64_t total = 0;
  for (const Part& part : parts) {
    File file;
    if (!file.OpenRead(part.path, err)) {
      PrintErr(err);
      return 1;
    }
    sizes.push_back(file.size());
    total += file.size();
  }
  if (total == 0) {
    PrintErr("все части пусты");
    return 1;
  }
  for (size_t i = 1; i + 1 < sizes.size(); ++i) {
    if (sizes[i] != sizes[0]) {
      PrintLine(Str("предупреждение: часть .%u имеет размер %s, а .%u — %s",
                    (unsigned)parts[i].index, HumanSize(sizes[i]).c_str(),
                    (unsigned)parts[0].index, HumanSize(sizes[0]).c_str()));
    }
  }
  if (sizes.size() > 1 && sizes.back() > sizes[0]) {
    PrintLine(Str("предупреждение: последняя часть больше остальных (%s против %s)",
                  HumanSize(sizes.back()).c_str(), HumanSize(sizes[0]).c_str()));
  }
  if (total % 4096 != 0) {
    PrintLine("предупреждение: общий размер не кратен 4096 — это может быть не образ super");
  }
  for (const Part& part : parts) {
    if (SamePath(part.path, out_path)) {
      PrintErr("выходной файл совпадает с одной из частей: " + out_path);
      return 1;
    }
  }
  if (FileExists(out_path) && parsed.switches.count("force") == 0) {
    PrintErr("файл уже существует (используйте --force): " + out_path);
    return 1;
  }

  File out;
  if (!out.Create(out_path, true, err)) {
    PrintErr(err);
    return 1;
  }
  if (!out.SetSize(total, true, err)) {
    PrintErr(err);
    return 1;
  }

  std::vector<uint8_t> buf(kCopyBuffer);
  Progress progress(total);
  uint64_t offset = 0;
  for (size_t i = 0; i < parts.size(); ++i) {
    File src;
    if (!src.OpenRead(parts[i].path, err)) {
      PrintErr(err);
      return 1;
    }
    uint64_t done = 0;
    while (done < sizes[i]) {
      const size_t take = (size_t)std::min<uint64_t>(sizes[i] - done, buf.size());
      if (!src.ReadExact(done, buf.data(), take, err)) {
        PrintErr(err);
        return 1;
      }
      if (!out.WriteAt(offset + done, buf.data(), take, err)) {
        PrintErr(err);
        return 1;
      }
      progress.Add(take);
      done += take;
    }
    offset += sizes[i];
  }
  progress.Finish();
  if (!out.Sync(err)) {
    PrintErr(err);
    return 1;
  }
  out.Close();

  PrintLine(Str("склеено частей: %zu", parts.size()));
  PrintLine(Str("размер: %s (%llu байт)", HumanSize(total).c_str(), (unsigned long long)total));
  PrintLine("образ: " + out_path);

  if (parsed.switches.count("no-manifest") == 0) {
    const std::string manifest = parsed.values.count("manifest") != 0
                                     ? parsed.values["manifest"]
                                     : PartsManifestPath(out_path);
    if (WritePartsManifest(manifest, sizes, err)) {
      PrintLine("список частей: " + manifest);
    } else {
      PrintLine("предупреждение: не удалось записать список частей: " + err);
    }
  }
  return 0;
}

int CmdSplit(const std::vector<std::string>& args) {
  ParsedArgs parsed = ParseArgs(args, {"output", "part-size", "manifest"}, {"force", "help"});
  if (!parsed.error.empty()) {
    PrintErr(parsed.error);
    return 2;
  }
  if (parsed.switches.count("help") != 0 || parsed.positional.empty() ||
      parsed.values.count("output") == 0) {
    PrintLine("superx split <образ> -o <префикс> [--part-size N | --manifest <файл>] [--force]");
    return 2;
  }

  const std::string image_path = parsed.positional[0];
  const std::string prefix = parsed.values["output"];
  std::string err;
  File image;
  if (!image.OpenRead(image_path, err)) {
    PrintErr(err);
    return 1;
  }
  const uint64_t total = image.size();
  if (total == 0) {
    PrintErr("образ пуст: " + image_path);
    return 1;
  }

  std::vector<uint64_t> sizes;
  bool have_sizes = false;
  auto manifest_it = parsed.values.find("manifest");
  if (manifest_it != parsed.values.end()) {
    if (!ReadPartsManifest(manifest_it->second, sizes, err)) {
      PrintErr(err);
      return 1;
    }
    have_sizes = true;
  } else if (parsed.values.count("part-size") != 0) {
    uint64_t part = 0;
    if (!ParseU64(parsed.values["part-size"], part) || part == 0) {
      PrintErr("некорректный --part-size: " + parsed.values["part-size"]);
      return 2;
    }
    if (part % 4096 != 0) {
      PrintLine("предупреждение: размер части не кратен 4096");
    }
    for (uint64_t offset = 0; offset < total; offset += part) {
      sizes.push_back(std::min<uint64_t>(part, total - offset));
    }
    have_sizes = true;
  } else {
    const std::string side = PartsManifestPath(image_path);
    if (FileExists(side)) {
      if (!ReadPartsManifest(side, sizes, err)) {
        PrintErr(err);
        return 1;
      }
      PrintLine("манифест частей: " + side);
      have_sizes = true;
    }
  }
  if (!have_sizes) {
    PrintErr("укажите --part-size или --manifest (либо положите рядом " +
             PartsManifestPath(image_path) + ")");
    return 2;
  }

  const uint64_t sum = SumSizes(sizes);
  if (sum != total) {
    PrintErr(Str("сумма частей (%s) не совпадает с размером образа (%s)",
                 HumanSize(sum).c_str(), HumanSize(total).c_str()));
    return 1;
  }
  for (uint64_t size : sizes) {
    if (size == 0) {
      PrintErr("нулевой размер части");
      return 1;
    }
  }

  std::vector<std::string> paths;
  paths.reserve(sizes.size());
  for (size_t i = 0; i < sizes.size(); ++i) {
    paths.push_back(prefix + "." + Str("%llu", (unsigned long long)i));
  }
  for (const std::string& path : paths) {
    if (SamePath(path, image_path)) {
      PrintErr("часть совпадает с исходным образом: " + path);
      return 1;
    }
    if (FileExists(path) && parsed.switches.count("force") == 0) {
      PrintErr("файл уже существует (используйте --force): " + path);
      return 1;
    }
  }

  std::vector<uint8_t> buf(kCopyBuffer);
  Progress progress(total);
  uint64_t offset = 0;
  for (size_t i = 0; i < sizes.size(); ++i) {
    File part;
    if (!part.Create(paths[i], true, err)) {
      PrintErr(err);
      return 1;
    }
    if (!part.SetSize(sizes[i], true, err)) {
      PrintErr(err);
      return 1;
    }
    uint64_t done = 0;
    while (done < sizes[i]) {
      const size_t take = (size_t)std::min<uint64_t>(sizes[i] - done, buf.size());
      if (!image.ReadExact(offset + done, buf.data(), take, err)) {
        PrintErr(err);
        return 1;
      }
      if (!part.WriteAt(done, buf.data(), take, err)) {
        PrintErr(err);
        return 1;
      }
      progress.Add(take);
      done += take;
    }
    if (!part.Sync(err)) {
      PrintErr(err);
      return 1;
    }
    part.Close();
    offset += sizes[i];
  }
  progress.Finish();

  PrintLine(Str("частей: %zu", sizes.size()));
  PrintLine(Str("размер: %s (%llu байт)", HumanSize(total).c_str(), (unsigned long long)total));
  PrintLine("префикс: " + prefix);
  return 0;
}

int CmdRemove(const std::vector<std::string>& args) {
  ParsedArgs parsed = ParseArgs(args, {}, {"help"});
  if (!parsed.error.empty()) {
    PrintErr(parsed.error);
    return 2;
  }
  if (parsed.switches.count("help") != 0 || parsed.positional.size() < 2) {
    PrintLine("superx remove <проект.txt> <раздел> [<раздел> ...]");
    return 2;
  }

  const std::string project_path = parsed.positional[0];
  const std::set<std::string> drop(parsed.positional.begin() + 1, parsed.positional.end());
  std::string err;
  Project project;
  if (!ReadProject(project_path, project, err)) {
    PrintErr("ошибка чтения проекта: " + err);
    return 1;
  }

  bool missing = false;
  for (const std::string& name : drop) {
    bool found = false;
    for (const LpPartitionRaw& part : project.meta.partitions) {
      if (NameOf(part.name, sizeof(part.name)) == name) {
        found = true;
        break;
      }
    }
    if (!found) {
      PrintErr("раздел не найден: " + name);
      missing = true;
    }
  }
  if (missing) return 1;

  std::vector<LpPartitionRaw> partitions;
  std::vector<LpExtentRaw> extents;
  std::vector<std::string> images;
  std::vector<std::string> hashes;
  partitions.reserve(project.meta.partitions.size());

  for (size_t i = 0; i < project.meta.partitions.size(); ++i) {
    const LpPartitionRaw& part = project.meta.partitions[i];
    const std::string name = NameOf(part.name, sizeof(part.name));
    if (drop.count(name) != 0) {
      PrintLine(Str("удалён раздел «%s»: %s, extents=%u", name.c_str(),
                    HumanSize(PartitionSizeBytes(project.meta, i)).c_str(),
                    (unsigned)part.num_extents));
      continue;
    }
    if (uint64_t(part.first_extent_index) + part.num_extents > project.meta.extents.size()) {
      PrintErr("проект повреждён: extents раздела «" + name + "» вне таблицы");
      return 1;
    }
    LpPartitionRaw copy = part;
    copy.first_extent_index = (uint32_t)extents.size();
    for (uint32_t e = 0; e < part.num_extents; ++e) {
      extents.push_back(project.meta.extents[part.first_extent_index + e]);
    }
    partitions.push_back(copy);
    images.push_back(i < project.image.size() ? project.image[i] : std::string());
    hashes.push_back(i < project.image_sha.size() ? project.image_sha[i] : std::string());
  }

  project.meta.partitions = partitions;
  project.meta.extents = extents;
  project.image = images;
  project.image_sha = hashes;

  if (!WriteProject(project_path, project, err)) {
    PrintErr(err);
    return 1;
  }
  PrintLine(Str("осталось разделов: %zu", project.meta.partitions.size()));
  PrintLine("проект: " + project_path);
  return 0;
}

int CmdSelftest(const std::vector<std::string>& args) {
  ParsedArgs parsed = ParseArgs(args, {}, {"help"});
  if (!parsed.error.empty()) {
    PrintErr(parsed.error);
    return 2;
  }

  int failures = 0;
  auto report = [&failures](const char* name, bool ok) {
    PrintLine(Str("  %s: %s", name, ok ? "OK" : "ОШИБКА"));
    if (!ok) ++failures;
  };

  {
    uint8_t digest[32];
    Sha256::Hash("abc", 3, digest);
    report("sha256(\"abc\")", Sha256ToHex(digest) ==
                                 "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  }
  {
    uint8_t digest[32];
    Sha256::Hash("", 0, digest);
    report("sha256(\"\")", Sha256ToHex(digest) ==
                               "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  }
  {
    std::string million(1000000, 'a');
    uint8_t digest[32];
    Sha256::Hash(million.data(), million.size(), digest);
    report("sha256(1e6 x 'a')",
           Sha256ToHex(digest) ==
               "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
  }

  {
    Meta meta;
    meta.minor_version = 2;
    meta.flags = 1;
    meta.block_devices.resize(1);
    SetName(meta.block_devices[0].partition_name, 36, "super");
    meta.block_devices[0].size = 8ull << 30;
    meta.block_devices[0].first_logical_sector = 2048;
    meta.block_devices[0].alignment = 1u << 20;
    meta.groups.resize(1);
    SetName(meta.groups[0].name, 36, "main");
    meta.partitions.resize(1);
    SetName(meta.partitions[0].name, 36, "system_a");
    meta.partitions[0].attributes = kAttrReadonly;
    meta.partitions[0].num_extents = 1;
    LpExtentRaw ext{};
    ext.num_sectors = 2048;
    ext.target_data = 4096;
    ext.target_type = kTargetLinear;
    meta.extents.push_back(ext);

    std::vector<uint8_t> bytes;
    std::string err;
    bool serialized = SerializeMetadata(meta, bytes, err);
    report("metadata: сериализация", serialized);

    Source src;
    std::string path = PathJoin(TempDirPath(), "superx-selftest-meta.bin");
    std::string ignored_err;
    WriteWholeFile(path, std::string(bytes.begin(), bytes.end()), ignored_err);
    if (!src.Open(path, err)) {
      report("metadata: чтение временного файла", false);
    } else {
      Meta parsed_meta;
      bool checksum_ok = false;
      uint32_t used = 0;
      bool read_ok = ReadMetadata(src, Geometry{65536, 2, 4096}, 0, parsed_meta, true, checksum_ok,
                                  used, err);
      bool same = read_ok && parsed_meta.partitions.size() == 1 &&
                  NameOf(parsed_meta.partitions[0].name, 36) == "system_a" &&
                  parsed_meta.minor_version == 2 && checksum_ok;
      report("metadata: разбор и контрольные суммы", same);
    }
    DeleteFileAt(path);
  }

  {
    const std::string raw_path = PathJoin(TempDirPath(), "superx-selftest-raw.bin");
    const std::string sparse_path = PathJoin(TempDirPath(), "superx-selftest-sparse.bin");
    std::string err;
    File raw;
    bool ok = raw.Create(raw_path, true, err) && raw.SetSize(4096 * 8, true, err);
    std::vector<uint8_t> data(4096 * 8, 0);
    for (size_t i = 0; i < data.size(); ++i) data[i] = (uint8_t)(i * 7 + 3);
    if (ok) ok = raw.WriteAt(4096, data.data(), 4096, err);
    if (ok) ok = raw.Sync(err);
    raw.Close();

    auto reader = [&data](uint64_t offset, void* buf, size_t len, std::string&) -> bool {
      std::memset(buf, 0, len);
      if (offset < 4096 * 8) {
        size_t take = (size_t)std::min<uint64_t>(len, 4096 * 8 - offset);
        std::memcpy(buf, data.data() + offset, take);
      }
      return true;
    };
    ok = ok && WriteSparseImage(sparse_path, 4096 * 8, 4096, reader, err);

    Source src;
    std::string sparse_err;
    if (!src.Open(sparse_path, sparse_err)) {
      report("sparse: запись/чтение", false);
    } else {
      std::vector<uint8_t> back(4096 * 8);
      bool read_ok = src.ReadAt(0, back.data(), back.size(), err) && back == data;
      report("sparse: запись/чтение", ok && read_ok && src.sparse());
    }
    DeleteFileAt(raw_path);
    DeleteFileAt(sparse_path);
  }

  if (failures == 0) {
    PrintLine("selftest: все проверки пройдены");
    return 0;
  }
  PrintLine(Str("selftest: ошибок %d", failures));
  return 1;
}

}  // namespace superx
