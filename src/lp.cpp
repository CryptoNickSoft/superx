#include "lp.h"

#include <algorithm>
#include <cstdarg>

#include "sha256.h"
#include "util.h"

namespace superx {
namespace {

template <typename T>
bool ParseTable(const uint8_t* tables, uint32_t tables_size, const LpTableDesc& desc,
                std::vector<T>& out, const char* what, std::string& err) {
  if (desc.num_entries == 0) {
    out.clear();
    return true;
  }
  if (desc.entry_size < sizeof(T)) {
    err = Str("некорректный размер записи таблицы %s: %u (ожидалось не меньше %u)", what,
              (unsigned)desc.entry_size, (unsigned)sizeof(T));
    return false;
  }
  uint64_t end = uint64_t(desc.offset) + uint64_t(desc.num_entries) * desc.entry_size;
  if (end > tables_size) {
    err = Str("таблица %s выходит за пределы метаданных", what);
    return false;
  }
  out.resize(desc.num_entries);
  for (uint32_t i = 0; i < desc.num_entries; ++i) {
    std::memcpy(&out[i], tables + desc.offset + size_t(i) * desc.entry_size, sizeof(T));
  }
  return true;
}

bool AddrsEqual(const uint8_t* a, const uint8_t* b, size_t len) {
  return std::memcmp(a, b, len) == 0;
}

}  // namespace

uint64_t TotalMetadataSize(const Geometry& geometry) {
  return uint64_t(kReservedBytes) +
         (uint64_t(kGeometryBlockSize) + uint64_t(geometry.metadata_max_size) *
                                            uint64_t(geometry.metadata_slot_count)) *
             2;
}

uint64_t PrimaryMetadataOffset(const Geometry& geometry, uint32_t slot) {
  return uint64_t(kReservedBytes) + uint64_t(kGeometryBlockSize) * 2 +
         uint64_t(geometry.metadata_max_size) * uint64_t(slot);
}

uint64_t BackupMetadataOffset(const Geometry& geometry, uint32_t slot) {
  uint64_t start = uint64_t(kReservedBytes) + uint64_t(kGeometryBlockSize) * 2 +
                   uint64_t(geometry.metadata_max_size) * uint64_t(geometry.metadata_slot_count);
  return start + uint64_t(geometry.metadata_max_size) * uint64_t(slot);
}

uint64_t MetadataEndSector(const Geometry& geometry) {
  return (TotalMetadataSize(geometry) + kSectorSize - 1) / kSectorSize;
}

std::string NameOf(const char* field, size_t size) {
  size_t len = 0;
  while (len < size && field[len] != '\0') ++len;
  return std::string(field, len);
}

void SetName(char* field, size_t size, const std::string& name) {
  std::memset(field, 0, size);
  std::memcpy(field, name.data(), std::min(size, name.size()));
}

bool ValidName(const std::string& name) {
  if (name.empty() || name.size() > kPartitionNameMax) return false;
  for (char c : name) {
    bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '_';
    if (!ok) return false;
  }
  return true;
}

bool ReadGeometry(Source& src, uint64_t offset, Geometry& geometry, uint32_t& struct_size,
                  bool check, bool& checksum_ok, std::string& err) {
  uint8_t block[kGeometryBlockSize];
  if (!src.ReadAt(offset, block, sizeof(block), err)) return false;

  LpGeometryRaw raw{};
  std::memcpy(&raw, block, sizeof(raw));
  if (raw.magic != kGeometryMagic) {
    err = Str("не найдена геометрия liblp по смещению %llu (magic 0x%08x)",
              (unsigned long long)offset, (unsigned)raw.magic);
    return false;
  }
  if (raw.struct_size < sizeof(LpGeometryRaw) || raw.struct_size > kGeometryBlockSize) {
    err = Str("некорректный размер структуры геометрии: %u", (unsigned)raw.struct_size);
    return false;
  }
  struct_size = raw.struct_size;

  uint8_t zeroed[kGeometryBlockSize];
  std::memcpy(zeroed, block, sizeof(zeroed));
  std::memset(zeroed + 8, 0, 32);
  uint8_t calculated[32];
  Sha256::Hash(zeroed, sizeof(LpGeometryRaw), calculated);
  checksum_ok = AddrsEqual(calculated, raw.checksum, 32);
  if (!checksum_ok && struct_size > sizeof(LpGeometryRaw)) {
    uint8_t calculated2[32];
    Sha256::Hash(zeroed, struct_size, calculated2);
    checksum_ok = AddrsEqual(calculated2, raw.checksum, 32);
  }
  if (!checksum_ok && check) {
    err = "контрольная сумма геометрии не совпадает";
    return false;
  }

  geometry.metadata_max_size = raw.metadata_max_size;
  geometry.metadata_slot_count = raw.metadata_slot_count;
  geometry.logical_block_size = raw.logical_block_size;

  if (geometry.metadata_max_size == 0 || geometry.metadata_max_size % kSectorSize != 0 ||
      geometry.metadata_max_size > kMaxMetadataSize) {
    err = Str("некорректный metadata_max_size: %u", (unsigned)geometry.metadata_max_size);
    return false;
  }
  if (geometry.metadata_slot_count == 0 || geometry.metadata_slot_count > 8) {
    err = Str("некорректное число слотов метаданных: %u",
              (unsigned)geometry.metadata_slot_count);
    return false;
  }
  if (geometry.logical_block_size < kSectorSize ||
      geometry.logical_block_size % kSectorSize != 0) {
    err = Str("некорректный logical_block_size: %u", (unsigned)geometry.logical_block_size);
    return false;
  }
  return true;
}

void SerializeGeometryBlock(const Geometry& geometry, uint8_t out[kGeometryBlockSize]) {
  LpGeometryRaw raw{};
  raw.magic = kGeometryMagic;
  raw.struct_size = sizeof(LpGeometryRaw);
  raw.metadata_max_size = geometry.metadata_max_size;
  raw.metadata_slot_count = geometry.metadata_slot_count;
  raw.logical_block_size = geometry.logical_block_size;
  std::memset(out, 0, kGeometryBlockSize);
  std::memcpy(out, &raw, sizeof(raw));

  uint8_t zeroed[kGeometryBlockSize];
  std::memcpy(zeroed, out, sizeof(zeroed));
  std::memset(zeroed + 8, 0, 32);
  uint8_t checksum[32];
  Sha256::Hash(zeroed, sizeof(LpGeometryRaw), checksum);
  std::memcpy(out + 8, checksum, 32);
}

bool ReadMetadata(Source& src, const Geometry& geometry, uint64_t offset, Meta& meta, bool check,
                  bool& checksum_ok, uint32_t& serialized_size, std::string& err) {
  checksum_ok = false;
  serialized_size = 0;

  uint8_t header_buf[kHeaderSizeV2];
  std::memset(header_buf, 0, sizeof(header_buf));
  if (!src.ReadAt(offset, header_buf, kHeaderSizeV0, err)) return false;

  LpHeaderRaw header{};
  std::memcpy(&header, header_buf, kHeaderSizeV0);
  if (header.magic != kHeaderMagic) {
    err = Str("не найден заголовок метаданных по смещению %llu (magic 0x%08x)",
              (unsigned long long)offset, (unsigned)header.magic);
    return false;
  }
  if (header.major_version != kMajorVersion) {
    err = Str("неподдерживаемая основная версия метаданных: %u",
              (unsigned)header.major_version);
    return false;
  }
  if (header.minor_version > kMinorVersionMax) {
    err = Str("слишком новая второстепенная версия метаданных: %u",
              (unsigned)header.minor_version);
    return false;
  }
  if (header.header_size < kHeaderSizeV0 || header.header_size > kHeaderSizeV2) {
    err = Str("некорректный размер заголовка метаданных: %u", (unsigned)header.header_size);
    return false;
  }
  if (header.header_size > kHeaderSizeV0 &&
      !src.ReadAt(offset + kHeaderSizeV0, header_buf + kHeaderSizeV0,
                  header.header_size - kHeaderSizeV0, err)) {
    return false;
  }
  std::memcpy(&header, header_buf, header.header_size);

  if (header.tables_size > geometry.metadata_max_size ||
      uint64_t(header.header_size) + header.tables_size > geometry.metadata_max_size) {
    err = Str("метаданные не влезают в metadata_max_size (%u байт)",
              (unsigned)geometry.metadata_max_size);
    return false;
  }

  std::vector<uint8_t> tables(header.tables_size);
  if (header.tables_size > 0 &&
      !src.ReadExact(offset + header.header_size, tables.data(), tables.size(), err)) {
    return false;
  }

  uint8_t header_copy[kHeaderSizeV2];
  std::memcpy(header_copy, header_buf, header.header_size);
  std::memset(header_copy + 12, 0, 32);
  uint8_t calculated[32];
  Sha256::Hash(header_copy, header.header_size, calculated);
  bool header_ok = AddrsEqual(calculated, header.header_checksum, 32);

  uint8_t tables_calc[32];
  Sha256::Hash(tables.data(), tables.size(), tables_calc);
  bool tables_ok = AddrsEqual(tables_calc, header.tables_checksum, 32);

  checksum_ok = header_ok && tables_ok;
  if (check && !checksum_ok) {
    err = header_ok ? "контрольная сумма таблиц метаданных не совпадает"
                    : "контрольная сумма заголовка метаданных не совпадает";
    return false;
  }

  meta = Meta{};
  meta.minor_version = header.minor_version;
  meta.flags = (header.header_size >= kHeaderSizeV2) ? header.flags : 0;
  meta.header_size = header.header_size;

  if (!ParseTable(tables.data(), header.tables_size, header.block_devices, meta.block_devices,
                  "block_devices", err)) {
    return false;
  }
  if (!ParseTable(tables.data(), header.tables_size, header.groups, meta.groups, "groups", err)) {
    return false;
  }
  if (!ParseTable(tables.data(), header.tables_size, header.extents, meta.extents, "extents",
                  err)) {
    return false;
  }
  if (!ParseTable(tables.data(), header.tables_size, header.partitions, meta.partitions,
                  "partitions", err)) {
    return false;
  }

  serialized_size = header.header_size + header.tables_size;
  return true;
}

bool SerializeMetadata(const Meta& meta, std::vector<uint8_t>& out, std::string& err) {
  uint16_t minor = meta.minor_version;
  if (minor > kMinorVersionMax) {
    err = Str("неподдерживаемая версия метаданных: 10.%u", (unsigned)minor);
    return false;
  }
  uint32_t header_size = (minor >= 2) ? kHeaderSizeV2 : kHeaderSizeV0;

  uint64_t part_bytes = uint64_t(meta.partitions.size()) * sizeof(LpPartitionRaw);
  uint64_t ext_bytes = uint64_t(meta.extents.size()) * sizeof(LpExtentRaw);
  uint64_t grp_bytes = uint64_t(meta.groups.size()) * sizeof(LpGroupRaw);
  uint64_t dev_bytes = uint64_t(meta.block_devices.size()) * sizeof(LpBlockDeviceRaw);
  uint64_t tables_size = part_bytes + ext_bytes + grp_bytes + dev_bytes;
  if (tables_size > 0x7FFFFFFFull) {
    err = "таблицы метаданных слишком велики";
    return false;
  }

  std::vector<uint8_t> tables((size_t)tables_size, 0);
  size_t offset = 0;
  for (const auto& p : meta.partitions) {
    LpPartitionRaw copy = p;
    if (minor < 2) copy.attributes &= kAttrMaskV0;
    std::memcpy(tables.data() + offset, &copy, sizeof(copy));
    offset += sizeof(copy);
  }
  uint64_t ext_offset = offset;
  for (const auto& e : meta.extents) {
    std::memcpy(tables.data() + offset, &e, sizeof(e));
    offset += sizeof(e);
  }
  uint64_t grp_offset = offset;
  for (const auto& g : meta.groups) {
    std::memcpy(tables.data() + offset, &g, sizeof(g));
    offset += sizeof(g);
  }
  uint64_t dev_offset = offset;
  for (const auto& d : meta.block_devices) {
    std::memcpy(tables.data() + offset, &d, sizeof(d));
    offset += sizeof(d);
  }

  LpHeaderRaw header{};
  header.magic = kHeaderMagic;
  header.major_version = kMajorVersion;
  header.minor_version = minor;
  header.header_size = header_size;
  header.tables_size = (uint32_t)tables_size;
  header.partitions.offset = 0;
  header.partitions.num_entries = (uint32_t)meta.partitions.size();
  header.partitions.entry_size = sizeof(LpPartitionRaw);
  header.extents.offset = (uint32_t)ext_offset;
  header.extents.num_entries = (uint32_t)meta.extents.size();
  header.extents.entry_size = sizeof(LpExtentRaw);
  header.groups.offset = (uint32_t)grp_offset;
  header.groups.num_entries = (uint32_t)meta.groups.size();
  header.groups.entry_size = sizeof(LpGroupRaw);
  header.block_devices.offset = (uint32_t)dev_offset;
  header.block_devices.num_entries = (uint32_t)meta.block_devices.size();
  header.block_devices.entry_size = sizeof(LpBlockDeviceRaw);
  header.flags = (header_size >= kHeaderSizeV2) ? meta.flags : 0;

  Sha256::Hash(tables.data(), tables.size(), header.tables_checksum);

  out.assign(size_t(header_size) + tables.size(), 0);
  std::memcpy(out.data(), &header, header_size);
  if (!tables.empty()) std::memcpy(out.data() + header_size, tables.data(), tables.size());

  uint8_t* hdr = out.data();
  std::memset(hdr + 12, 0, 32);
  uint8_t header_checksum[32];
  Sha256::Hash(hdr, header_size, header_checksum);
  std::memcpy(hdr + 12, header_checksum, 32);
  return true;
}

uint64_t PartitionSizeBytes(const Meta& meta, size_t partition_index) {
  if (partition_index >= meta.partitions.size()) return 0;
  const auto& p = meta.partitions[partition_index];
  uint64_t total = 0;
  for (uint32_t i = 0; i < p.num_extents; ++i) {
    uint64_t idx = uint64_t(p.first_extent_index) + i;
    if (idx >= meta.extents.size()) return total;
    total += meta.extents[(size_t)idx].num_sectors * kSectorSize;
  }
  return total;
}

std::string AttributesText(uint32_t attributes) {
  std::string text;
  auto add = [&text](const char* name) {
    if (!text.empty()) text += "|";
    text += name;
  };
  if (attributes & kAttrReadonly) add("READONLY");
  if (attributes & kAttrSlotSuffixed) add("SLOT_SUFFIXED");
  if (attributes & kAttrUpdated) add("UPDATED");
  if (attributes & kAttrDisabled) add("DISABLED");
  if (text.empty()) text = "NONE";
  return text;
}

std::string TargetTypeText(uint32_t type) {
  switch (type) {
    case kTargetLinear:
      return "linear";
    case kTargetZero:
      return "zero";
    default:
      return Str("unknown(%u)", (unsigned)type);
  }
}

void ValidateMetadata(const Meta& meta, const Geometry& geometry, uint64_t device_size,
                      std::vector<std::string>& problems) {
  if (meta.block_devices.empty()) {
    problems.push_back("ошибка: в метаданных нет ни одного block device");
  }
  if (meta.partitions.empty()) {
    problems.push_back("предупреждение: в метаданных нет ни одного раздела");
  }

  std::vector<bool> group_used(meta.groups.size(), false);
  for (size_t i = 0; i < meta.partitions.size(); ++i) {
    const auto& p = meta.partitions[i];
    std::string name = NameOf(p.name, sizeof(p.name));
    if (!ValidName(name)) {
      problems.push_back(Str("ошибка: некорректное имя раздела «%s»", name.c_str()));
    }
    for (size_t j = i + 1; j < meta.partitions.size(); ++j) {
      if (NameOf(meta.partitions[j].name, sizeof(p.name)) == name) {
        problems.push_back(Str("ошибка: имя раздела «%s» встречается дважды", name.c_str()));
        break;
      }
    }
    if (p.group_index >= meta.groups.size()) {
      problems.push_back(Str("ошибка: раздел «%s» ссылается на несуществующую группу %u",
                             name.c_str(), (unsigned)p.group_index));
    } else {
      group_used[p.group_index] = true;
    }
    if (p.num_extents == 0) {
      problems.push_back(Str("ошибка: у раздела «%s» нет ни одного extent", name.c_str()));
    }
    if (uint64_t(p.first_extent_index) + p.num_extents > meta.extents.size()) {
      problems.push_back(Str("ошибка: extents раздела «%s» выходят за пределы таблицы",
                             name.c_str()));
      continue;
    }
    for (uint32_t k = 0; k < p.num_extents; ++k) {
      const auto& e = meta.extents[p.first_extent_index + k];
      if (e.target_type == kTargetLinear) {
        if (e.target_source >= meta.block_devices.size()) {
          problems.push_back(Str("ошибка: extent раздела «%s» ссылается на устройство %u",
                                 name.c_str(), (unsigned)e.target_source));
          continue;
        }
        uint64_t limit = meta.block_devices[e.target_source].size;
        if (limit == 0) limit = device_size;
        uint64_t end = (e.target_data + e.num_sectors) * kSectorSize;
        if (end > limit) {
          problems.push_back(Str("ошибка: extent раздела «%s» выходит за пределы устройства "
                                 "(конец %llu > размер %llu)",
                                 name.c_str(), (unsigned long long)end,
                                 (unsigned long long)limit));
        }
      } else if (e.target_type == kTargetZero) {
        if (e.target_data != 0 || e.target_source != 0) {
          problems.push_back(Str("предупреждение: zero-extent раздела «%s» содержит ненулевые "
                                 "поля target",
                                 name.c_str()));
        }
      } else {
        problems.push_back(Str("ошибка: неизвестный тип extent %u у раздела «%s»",
                               (unsigned)e.target_type, name.c_str()));
      }
    }
  }

  std::vector<std::pair<uint64_t, uint64_t>> ranges;
  for (size_t i = 0; i < meta.extents.size(); ++i) {
    const auto& e = meta.extents[i];
    if (e.target_type != kTargetLinear) continue;
    ranges.emplace_back(e.target_data, e.target_data + e.num_sectors);
  }
  std::sort(ranges.begin(), ranges.end());
  for (size_t i = 1; i < ranges.size(); ++i) {
    if (ranges[i].first < ranges[i - 1].second) {
      problems.push_back(Str("ошибка: физические области разделов пересекаются (сектор %llu)",
                             (unsigned long long)ranges[i].first));
      break;
    }
  }

  for (size_t i = 0; i < meta.groups.size(); ++i) {
    const auto& g = meta.groups[i];
    if (g.maximum_size == 0) continue;
    uint64_t used = 0;
    for (size_t j = 0; j < meta.partitions.size(); ++j) {
      if (meta.partitions[j].group_index == i) used += PartitionSizeBytes(meta, j);
    }
    if (used > g.maximum_size) {
      problems.push_back(Str("предупреждение: группа «%s» переполнена (%llu > %llu байт)",
                             NameOf(g.name, sizeof(g.name)).c_str(), (unsigned long long)used,
                             (unsigned long long)g.maximum_size));
    }
  }

  if (!meta.block_devices.empty()) {
    const uint64_t meta_end = TotalMetadataSize(geometry);
    const uint64_t first_byte = meta.block_devices[0].first_logical_sector * kSectorSize;
    if (first_byte < meta_end) {
      problems.push_back(Str("ошибка: first_logical_sector (%llu) заходит в область метаданных "
                             "(%llu байт)",
                             (unsigned long long)meta.block_devices[0].first_logical_sector,
                             (unsigned long long)meta_end));
    }
  }
}

}  // namespace superx
