#include "project.h"

#include <algorithm>

#include "util.h"

namespace superx {
namespace {

struct FlagName {
  const char* name;
  uint32_t value;
};

const std::vector<FlagName>& MetadataFlags() {
  static const std::vector<FlagName> kFlags = {{"virtual_ab", 1u << 0}, {"overlays", 1u << 1}};
  return kFlags;
}

const std::vector<FlagName>& PartitionFlags() {
  static const std::vector<FlagName> kFlags = {{"readonly", kAttrReadonly},
                                               {"slot_suffixed", kAttrSlotSuffixed},
                                               {"updated", kAttrUpdated},
                                               {"disabled", kAttrDisabled}};
  return kFlags;
}

const std::vector<FlagName>& GroupFlags() {
  static const std::vector<FlagName> kFlags = {{"slot_suffixed", kGroupSlotSuffixed}};
  return kFlags;
}

const std::vector<FlagName>& DeviceFlags() {
  static const std::vector<FlagName> kFlags = {{"slot_suffixed", kBlockDeviceSlotSuffixed}};
  return kFlags;
}

std::string TrimComment(const std::string& line) {
  size_t cut = std::string::npos;
  for (size_t i = 0; i < line.size(); ++i) {
    if (line[i] == '#' && (i == 0 || line[i - 1] == ' ' || line[i - 1] == '\t')) {
      cut = i;
      break;
    }
  }
  return cut == std::string::npos ? line : line.substr(0, cut);
}

std::string FlagText(uint32_t value, const std::vector<FlagName>& names) {
  if (value == 0) return "none";
  std::string out;
  uint32_t known = 0;
  for (const auto& flag : names) {
    if ((value & flag.value) == flag.value && flag.value != 0) {
      if (!out.empty()) out += "|";
      out += flag.name;
      known |= flag.value;
    }
  }
  const uint32_t rest = value & ~known;
  if (rest != 0) {
    if (!out.empty()) out += "|";
    out += Str("0x%x", (unsigned)rest);
  }
  return out;
}

bool ParseFlagList(const std::string& text, const std::vector<FlagName>& names, uint32_t& out,
                   std::string& err) {
  out = 0;
  const std::string source = ToLower(Trim(text));
  if (source.empty() || source == "none" || source == "no" || source == "0") return true;
  if (StartsWith(source, "0x")) {
    uint64_t value = 0;
    if (!ParseU64(source, value) || value > 0xFFFFFFFFull) {
      err = "некорректные флаги: " + text;
      return false;
    }
    out = (uint32_t)value;
    return true;
  }

  std::string token;
  auto flush = [&]() -> bool {
    if (token.empty()) return true;
    for (const auto& flag : names) {
      if (token == flag.name) {
        out |= flag.value;
        token.clear();
        return true;
      }
    }
    uint64_t value = 0;
    if (StartsWith(token, "0x") && ParseU64(token, value) && value <= 0xFFFFFFFFull) {
      out |= (uint32_t)value;
      token.clear();
      return true;
    }
    err = "неизвестный флаг «" + token + "»";
    return false;
  };

  for (char c : source) {
    if (c == '|' || c == ',' || c == '+' || c == ' ' || c == '\t') {
      if (!flush()) return false;
    } else {
      token.push_back(c);
    }
  }
  return flush();
}

bool ParseExtentValue(const std::string& text, LpExtentRaw& ext, std::string& err) {
  std::string body = Trim(text);
  if (body.empty()) {
    err = "пустой extent";
    return false;
  }

  uint32_t forced_type = 0xFFFFFFFFu;
  const size_t type_pos = ToLower(body).find("type=");
  if (type_pos != std::string::npos) {
    uint32_t parsed = 0;
    if (!ParseU32(Trim(body.substr(type_pos + 5)), parsed)) {
      err = "некорректный type= в extent";
      return false;
    }
    forced_type = parsed;
    body = Trim(body.substr(0, type_pos));
  }

  ext = LpExtentRaw{};
  const size_t at = body.find('@');
  if (at == std::string::npos) {
    const size_t space = body.find_last_of(" \t");
    if (space == std::string::npos) {
      err = "extent: нужно «<размер> @ <адрес>» или «<размер> zero»";
      return false;
    }
    const std::string size_text = Trim(body.substr(0, space));
    const std::string kind = ToLower(Trim(body.substr(space + 1)));
    if (kind != "zero") {
      err = "extent: неизвестный тип «" + kind + "»";
      return false;
    }
    uint64_t bytes = 0;
    if (!ParseSize(size_text, bytes)) {
      err = "extent: некорректный размер «" + size_text + "»";
      return false;
    }
    if (bytes == 0 || bytes % kSectorSize != 0) {
      err = "extent: размер должен быть кратен 512 байтам";
      return false;
    }
    ext.num_sectors = bytes / kSectorSize;
    ext.target_type = forced_type == 0xFFFFFFFFu ? kTargetZero : forced_type;
    return true;
  }

  const std::string size_text = Trim(body.substr(0, at));
  const std::string address_text = Trim(body.substr(at + 1));
  uint64_t bytes = 0;
  uint64_t address = 0;
  if (!ParseSize(size_text, bytes)) {
    err = "extent: некорректный размер «" + size_text + "»";
    return false;
  }
  if (!ParseSize(address_text, address)) {
    err = "extent: некорректный адрес «" + address_text + "»";
    return false;
  }
  if (bytes == 0 || bytes % kSectorSize != 0) {
    err = "extent: размер должен быть кратен 512 байтам";
    return false;
  }
  if (address % kSectorSize != 0) {
    err = "extent: адрес должен быть кратен 512 байтам";
    return false;
  }
  ext.num_sectors = bytes / kSectorSize;
  ext.target_type = forced_type == 0xFFFFFFFFu ? kTargetLinear : forced_type;
  ext.target_data = address / kSectorSize;
  return true;
}

std::vector<std::string> TokenizeLine(const std::string& line) {
  std::vector<std::string> tokens;
  size_t i = 0;
  while (i < line.size()) {
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r')) ++i;
    if (i >= line.size() || line[i] == '#') break;

    std::string token;
    bool quoted = false;
    while (i < line.size()) {
      char c = line[i];
      if (quoted) {
        if (c == '"') {
          quoted = false;
          ++i;
        } else {
          token.push_back(c);
          ++i;
        }
        continue;
      }
      if (c == '"') {
        quoted = true;
        ++i;
        continue;
      }
      if (c == ' ' || c == '\t' || c == '\r' || c == '#') break;
      token.push_back(c);
      ++i;
    }
    tokens.push_back(token);
  }
  return tokens;
}

struct Entry {
  std::string key;
  std::string value;
};

bool SplitEntry(const std::string& token, Entry& entry) {
  const size_t pos = token.find('=');
  if (pos == std::string::npos) {
    entry.key = token;
    entry.value.clear();
    return true;
  }
  entry.key = token.substr(0, pos);
  entry.value = token.substr(pos + 1);
  return true;
}

uint32_t ParseFlagsV1(const std::string& value) {
  uint64_t parsed = 0;
  if (!ParseU64(value, parsed)) return 0;
  return (uint32_t)parsed;
}

bool ParseV1(const std::string& text, Project& project, std::string& err) {
  project = Project{};

  struct PendingPartition {
    uint32_t index = 0;
    LpPartitionRaw raw{};
    std::string group_name;
    std::string image;
    std::string sha;
  };
  struct PendingExtent {
    uint32_t index = 0;
    std::string partition_name;
    LpExtentRaw raw{};
  };

  std::vector<PendingPartition> pending_partitions;
  std::vector<PendingExtent> pending_extents;
  bool got_version = false;
  bool got_geometry = false;

  size_t line_no = 0;
  size_t pos = 0;
  while (pos <= text.size()) {
    const size_t nl = text.find('\n', pos);
    const std::string line =
        (nl == std::string::npos) ? text.substr(pos) : text.substr(pos, nl - pos);
    pos = (nl == std::string::npos) ? text.size() + 1 : nl + 1;
    ++line_no;

    const std::vector<std::string> tokens = TokenizeLine(line);
    if (tokens.empty()) continue;
    const std::string record = tokens[0];
    std::vector<Entry> entries;
    for (size_t i = 1; i < tokens.size(); ++i) {
      Entry e;
      SplitEntry(tokens[i], e);
      entries.push_back(e);
    }

    auto find = [&entries](const char* key) -> const Entry* {
      for (const auto& e : entries) {
        if (e.key == key) return &e;
      }
      return nullptr;
    };

    if (record == "superx-project") {
      if (tokens.size() < 2 || tokens[1] != "1") {
        err = Str("строка %zu: поддерживается только версия формата 1 (старый формат)", line_no);
        return false;
      }
      got_version = true;
    } else if (record == "geometry") {
      const Entry* max_size = find("metadata_max_size");
      const Entry* slots = find("metadata_slot_count");
      const Entry* block = find("logical_block_size");
      if (!max_size || !slots || !block ||
          !ParseU32(max_size->value, project.geometry.metadata_max_size) ||
          !ParseU32(slots->value, project.geometry.metadata_slot_count) ||
          !ParseU32(block->value, project.geometry.logical_block_size)) {
        err = Str("строка %zu: некорректная запись geometry", line_no);
        return false;
      }
      got_geometry = true;
    } else if (record == "metadata") {
      const Entry* minor = find("minor");
      const Entry* flags = find("flags");
      uint32_t value = 0;
      if (minor && ParseU32(minor->value, value)) project.meta.minor_version = (uint16_t)value;
      if (flags) project.meta.flags = ParseFlagsV1(flags->value);
    } else if (record == "blockdev") {
      unsigned index = (unsigned)project.meta.block_devices.size();
      const Entry* idx = find("index");
      if (idx) {
        uint32_t parsed = 0;
        if (!ParseU32(idx->value, parsed)) {
          err = Str("строка %zu: некорректный index", line_no);
          return false;
        }
        index = parsed;
      }
      if (project.meta.block_devices.size() <= index) {
        project.meta.block_devices.resize(index + 1);
      }
      LpBlockDeviceRaw dev{};
      const Entry* name = find("partition_name");
      const Entry* size = find("size");
      const Entry* first = find("first_logical_sector");
      const Entry* alignment = find("alignment");
      const Entry* alignment_offset = find("alignment_offset");
      const Entry* flags = find("flags");
      if (name) SetName(dev.partition_name, sizeof(dev.partition_name), name->value);
      uint64_t v = 0;
      if (size && !ParseU64(size->value, v)) {
        err = Str("строка %zu: некорректный size", line_no);
        return false;
      }
      dev.size = v;
      v = 0;
      if (first && !ParseU64(first->value, v)) {
        err = Str("строка %zu: некорректный first_logical_sector", line_no);
        return false;
      }
      dev.first_logical_sector = v;
      if (alignment && !ParseU32(alignment->value, dev.alignment)) {
        err = Str("строка %zu: некорректный alignment", line_no);
        return false;
      }
      if (alignment_offset && !ParseU32(alignment_offset->value, dev.alignment_offset)) {
        err = Str("строка %zu: некорректный alignment_offset", line_no);
        return false;
      }
      if (flags) dev.flags = ParseFlagsV1(flags->value);
      project.meta.block_devices[index] = dev;
    } else if (record == "group") {
      unsigned index = (unsigned)project.meta.groups.size();
      const Entry* idx = find("index");
      if (idx) {
        uint32_t parsed = 0;
        if (!ParseU32(idx->value, parsed)) {
          err = Str("строка %zu: некорректный index", line_no);
          return false;
        }
        index = parsed;
      }
      if (project.meta.groups.size() <= index) project.meta.groups.resize(index + 1);
      LpGroupRaw grp{};
      const Entry* name = find("name");
      const Entry* maximum = find("maximum_size");
      const Entry* flags = find("flags");
      if (name) SetName(grp.name, sizeof(grp.name), name->value);
      uint64_t v = 0;
      if (maximum && !ParseU64(maximum->value, v)) {
        err = Str("строка %zu: некорректный maximum_size", line_no);
        return false;
      }
      grp.maximum_size = v;
      if (flags) grp.flags = ParseFlagsV1(flags->value);
      project.meta.groups[index] = grp;
    } else if (record == "partition") {
      PendingPartition part;
      const Entry* idx = find("index");
      if (!idx || !ParseU32(idx->value, part.index)) {
        err = Str("строка %zu: у partition отсутствует корректный index", line_no);
        return false;
      }
      const Entry* name = find("name");
      const Entry* attributes = find("attributes");
      const Entry* group = find("group");
      const Entry* image = find("image");
      const Entry* sha = find("sha256");
      if (!name) {
        err = Str("строка %zu: у partition отсутствует name", line_no);
        return false;
      }
      SetName(part.raw.name, sizeof(part.raw.name), name->value);
      if (attributes) part.raw.attributes = ParseFlagsV1(attributes->value);
      if (group) part.group_name = group->value;
      if (image) part.image = image->value;
      if (sha && sha->value != "-") part.sha = ToLower(sha->value);
      pending_partitions.push_back(part);
    } else if (record == "extent") {
      PendingExtent ext;
      const Entry* idx = find("index");
      if (!idx || !ParseU32(idx->value, ext.index)) {
        err = Str("строка %zu: у extent отсутствует корректный index", line_no);
        return false;
      }
      const Entry* owner = find("partition");
      const Entry* type = find("type");
      const Entry* sectors = find("sectors");
      const Entry* target = find("target");
      const Entry* source = find("source");
      if (!owner || !type || !sectors) {
        err = Str("строка %zu: неполная запись extent", line_no);
        return false;
      }
      ext.partition_name = owner->value;
      const std::string type_text = ToLower(type->value);
      if (type_text == "linear") {
        ext.raw.target_type = kTargetLinear;
      } else if (type_text == "zero") {
        ext.raw.target_type = kTargetZero;
      } else {
        uint32_t parsed = 0;
        if (!ParseU32(type->value, parsed)) {
          err = Str("строка %zu: неизвестный тип extent «%s»", line_no, type->value.c_str());
          return false;
        }
        ext.raw.target_type = parsed;
      }
      if (!ParseU64(sectors->value, ext.raw.num_sectors)) {
        err = Str("строка %zu: некорректный sectors", line_no);
        return false;
      }
      uint64_t v = 0;
      if (target && !ParseU64(target->value, v)) {
        err = Str("строка %zu: некорректный target", line_no);
        return false;
      }
      ext.raw.target_data = v;
      if (source && !ParseU32(source->value, ext.raw.target_source)) {
        err = Str("строка %zu: некорректный source", line_no);
        return false;
      }
      pending_extents.push_back(ext);
    } else {
      err = Str("строка %zu: неизвестная запись «%s»", line_no, record.c_str());
      return false;
    }
  }

  if (!got_version) {
    err = "файл проекта не содержит заголовок superx-project";
    return false;
  }
  if (!got_geometry) {
    err = "файл проекта не содержит строку geometry";
    return false;
  }

  std::sort(pending_partitions.begin(), pending_partitions.end(),
            [](const PendingPartition& a, const PendingPartition& b) { return a.index < b.index; });
  project.meta.partitions.resize(pending_partitions.size());
  project.image.resize(pending_partitions.size());
  project.image_sha.resize(pending_partitions.size());
  for (size_t i = 0; i < pending_partitions.size(); ++i) {
    if (pending_partitions[i].index != i) {
      err = Str("нарушена нумерация разделов: ожидался index=%zu", i);
      return false;
    }
    project.meta.partitions[i] = pending_partitions[i].raw;
    project.image[i] = pending_partitions[i].image;
    project.image_sha[i] = pending_partitions[i].sha;
  }

  for (size_t i = 0; i < project.meta.partitions.size(); ++i) {
    const std::string group_name = pending_partitions[i].group_name;
    if (group_name.empty()) {
      project.meta.partitions[i].group_index = 0;
      continue;
    }
    bool found = false;
    for (size_t g = 0; g < project.meta.groups.size(); ++g) {
      if (NameOf(project.meta.groups[g].name, sizeof(project.meta.groups[g].name)) == group_name) {
        project.meta.partitions[i].group_index = (uint32_t)g;
        found = true;
        break;
      }
    }
    if (!found) {
      err = Str("раздел «%s» ссылается на неизвестную группу «%s»",
                NameOf(project.meta.partitions[i].name,
                       sizeof(project.meta.partitions[i].name)).c_str(),
                group_name.c_str());
      return false;
    }
  }

  std::sort(pending_extents.begin(), pending_extents.end(),
            [](const PendingExtent& a, const PendingExtent& b) { return a.index < b.index; });
  project.meta.extents.clear();
  for (size_t i = 0; i < pending_extents.size(); ++i) {
    if (pending_extents[i].index != i) {
      err = Str("нарушена нумерация extents: ожидался index=%zu", i);
      return false;
    }
  }

  std::vector<bool> first_seen(project.meta.partitions.size(), false);
  for (const auto& ext : pending_extents) {
    size_t owner = project.meta.partitions.size();
    for (size_t p = 0; p < project.meta.partitions.size(); ++p) {
      if (NameOf(project.meta.partitions[p].name, sizeof(project.meta.partitions[p].name)) ==
          ext.partition_name) {
        owner = p;
        break;
      }
    }
    if (owner == project.meta.partitions.size()) {
      err = Str("extent ссылается на неизвестный раздел «%s»", ext.partition_name.c_str());
      return false;
    }
    if (!first_seen[owner]) {
      project.meta.partitions[owner].first_extent_index = (uint32_t)project.meta.extents.size();
      project.meta.partitions[owner].num_extents = 0;
      first_seen[owner] = true;
    }
    project.meta.partitions[owner].num_extents++;
    project.meta.extents.push_back(ext.raw);
  }
  for (size_t p = 0; p < project.meta.partitions.size(); ++p) {
    if (!first_seen[p]) {
      project.meta.partitions[p].first_extent_index = (uint32_t)project.meta.extents.size();
      project.meta.partitions[p].num_extents = 0;
    }
  }
  return true;
}

enum SectionKind { kNone, kGeometry, kMetadata, kDevice, kGroup, kPartition };

bool ParseV2(const std::string& text, Project& project, std::string& err) {
  struct PartState {
    LpPartitionRaw raw{};
    std::string group;
    std::string image;
    std::string sha;
    std::vector<LpExtentRaw> extents;
  };

  project = Project{};
  Geometry geometry;
  Meta meta;
  meta.minor_version = kMinorVersionMax;

  std::vector<LpBlockDeviceRaw> devices;
  std::vector<LpGroupRaw> groups;
  std::vector<PartState> parts;
  SectionKind section = kNone;
  size_t current_device = 0;
  size_t current_group = 0;
  size_t current_partition = 0;

  size_t line_no = 0;
  size_t pos = 0;
  while (pos <= text.size()) {
    const size_t nl = text.find('\n', pos);
    const std::string raw_line =
        (nl == std::string::npos) ? text.substr(pos) : text.substr(pos, nl - pos);
    pos = (nl == std::string::npos) ? text.size() + 1 : nl + 1;
    ++line_no;

    const std::string line = Trim(TrimComment(raw_line));
    if (line.empty()) continue;
    if (StartsWith(line, "superx-project")) continue;

    if (line[0] == '[') {
      if (line.back() != ']') {
        err = Str("строка %zu: незакрытая секция", line_no);
        return false;
      }
      const std::string inner = Trim(line.substr(1, line.size() - 2));
      const size_t space = inner.find_first_of(" \t");
      const std::string kind =
          ToLower(space == std::string::npos ? inner : inner.substr(0, space));
      const std::string rest = space == std::string::npos ? std::string() : Trim(inner.substr(space + 1));

      if (kind == "geometry") {
        section = kGeometry;
      } else if (kind == "metadata") {
        section = kMetadata;
      } else if (kind == "device") {
        uint32_t index = (uint32_t)devices.size();
        if (!rest.empty() && !ParseU32(rest, index)) {
          err = Str("строка %zu: некорректный номер устройства «%s»", line_no, rest.c_str());
          return false;
        }
        if (devices.size() <= index) devices.resize(index + 1);
        current_device = index;
        section = kDevice;
      } else if (kind == "group") {
        if (rest.empty()) {
          err = Str("строка %zu: у секции [group] нет имени", line_no);
          return false;
        }
        LpGroupRaw grp{};
        SetName(grp.name, sizeof(grp.name), rest);
        groups.push_back(grp);
        current_group = groups.size() - 1;
        section = kGroup;
      } else if (kind == "partition") {
        if (rest.empty()) {
          err = Str("строка %zu: у секции [partition] нет имени", line_no);
          return false;
        }
        PartState part;
        SetName(part.raw.name, sizeof(part.raw.name), rest);
        parts.push_back(part);
        current_partition = parts.size() - 1;
        section = kPartition;
      } else {
        err = Str("строка %zu: неизвестная секция [%s]", line_no, kind.c_str());
        return false;
      }
      continue;
    }

    const size_t eq = line.find('=');
    if (eq == std::string::npos) {
      err = Str("строка %zu: ожидалось «ключ = значение»", line_no);
      return false;
    }
    const std::string key = ToLower(Trim(line.substr(0, eq)));
    std::string value = Trim(line.substr(eq + 1));

    if (section == kNone) {
      err = Str("строка %zu: значение вне секции", line_no);
      return false;
    }

    if (section == kGeometry) {
      if (key == "metadata_max_size") {
        uint64_t v = 0;
        if (!ParseSize(value, v) || v > 0xFFFFFFFFull) {
          err = Str("строка %zu: некорректный metadata_max_size", line_no);
          return false;
        }
        geometry.metadata_max_size = (uint32_t)v;
      } else if (key == "metadata_slots" || key == "metadata_slot_count") {
        if (!ParseU32(value, geometry.metadata_slot_count)) {
          err = Str("строка %zu: некорректный metadata_slots", line_no);
          return false;
        }
      } else if (key == "logical_block_size") {
        uint64_t v = 0;
        if (!ParseSize(value, v) || v > 0xFFFFFFFFull) {
          err = Str("строка %zu: некорректный logical_block_size", line_no);
          return false;
        }
        geometry.logical_block_size = (uint32_t)v;
      } else {
        err = Str("строка %zu: неизвестный ключ «%s» в [geometry]", line_no, key.c_str());
        return false;
      }
    } else if (section == kMetadata) {
      if (key == "version") {
        const size_t dot = value.find('.');
        uint32_t major = 10;
        uint32_t minor = 0;
        if (dot == std::string::npos) {
          if (!ParseU32(value, minor)) {
            err = Str("строка %zu: некорректная версия «%s»", line_no, value.c_str());
            return false;
          }
        } else if (!ParseU32(value.substr(0, dot), major) ||
                   !ParseU32(value.substr(dot + 1), minor)) {
          err = Str("строка %zu: некорректная версия «%s»", line_no, value.c_str());
          return false;
        }
        if (major != kMajorVersion || minor > kMinorVersionMax) {
          err = Str("строка %zu: поддерживаются версии 10.0..10.%u", line_no,
                    (unsigned)kMinorVersionMax);
          return false;
        }
        meta.minor_version = (uint16_t)minor;
      } else if (key == "flags") {
        if (!ParseFlagList(value, MetadataFlags(), meta.flags, err)) {
          err = Str("строка %zu: %s", line_no, err.c_str());
          return false;
        }
      } else {
        err = Str("строка %zu: неизвестный ключ «%s» в [metadata]", line_no, key.c_str());
        return false;
      }
    } else if (section == kDevice) {
      LpBlockDeviceRaw& dev = devices[current_device];
      if (key == "name") {
        SetName(dev.partition_name, sizeof(dev.partition_name), value);
      } else if (key == "size") {
        uint64_t v = 0;
        if (!ParseSize(value, v)) {
          err = Str("строка %zu: некорректный size «%s»", line_no, value.c_str());
          return false;
        }
        dev.size = v;
      } else if (key == "first_data") {
        uint64_t v = 0;
        if (!ParseSize(value, v) || v % kSectorSize != 0) {
          err = Str("строка %zu: first_data должен быть кратен 512 байтам", line_no);
          return false;
        }
        dev.first_logical_sector = v / kSectorSize;
      } else if (key == "alignment") {
        uint64_t v = 0;
        if (!ParseSize(value, v) || v > 0xFFFFFFFFull) {
          err = Str("строка %zu: некорректный alignment", line_no);
          return false;
        }
        dev.alignment = (uint32_t)v;
      } else if (key == "alignment_offset") {
        uint64_t v = 0;
        if (!ParseSize(value, v) || v > 0xFFFFFFFFull) {
          err = Str("строка %zu: некорректный alignment_offset", line_no);
          return false;
        }
        dev.alignment_offset = (uint32_t)v;
      } else if (key == "flags") {
        if (!ParseFlagList(value, DeviceFlags(), dev.flags, err)) {
          err = Str("строка %zu: %s", line_no, err.c_str());
          return false;
        }
      } else {
        err = Str("строка %zu: неизвестный ключ «%s» в [device]", line_no, key.c_str());
        return false;
      }
    } else if (section == kGroup) {
      LpGroupRaw& grp = groups[current_group];
      if (key == "maximum" || key == "maximum_size") {
        uint64_t v = 0;
        if (!ParseSize(value, v)) {
          err = Str("строка %zu: некорректный maximum «%s»", line_no, value.c_str());
          return false;
        }
        grp.maximum_size = v;
      } else if (key == "flags") {
        if (!ParseFlagList(value, GroupFlags(), grp.flags, err)) {
          err = Str("строка %zu: %s", line_no, err.c_str());
          return false;
        }
      } else {
        err = Str("строка %zu: неизвестный ключ «%s» в [group]", line_no, key.c_str());
        return false;
      }
    } else {
      PartState& part = parts[current_partition];
      if (key == "group") {
        part.group = value;
      } else if (key == "attributes") {
        if (!ParseFlagList(value, PartitionFlags(), part.raw.attributes, err)) {
          err = Str("строка %zu: %s", line_no, err.c_str());
          return false;
        }
      } else if (key == "image") {
        part.image = value;
      } else if (key == "sha256") {
        part.sha = (value == "-") ? std::string() : ToLower(value);
      } else if (key == "extent") {
        LpExtentRaw ext{};
        if (!ParseExtentValue(value, ext, err)) {
          err = Str("строка %zu: %s", line_no, err.c_str());
          return false;
        }
        part.extents.push_back(ext);
      } else {
        err = Str("строка %zu: неизвестный ключ «%s» в [partition]", line_no, key.c_str());
        return false;
      }
    }
  }

  if (devices.empty()) {
    err = "в проекте нет секции [device]";
    return false;
  }
  if (geometry.metadata_max_size == 0 || geometry.metadata_max_size % kSectorSize != 0) {
    err = "metadata_max_size должен быть больше нуля и кратен 512 байтам";
    return false;
  }
  if (geometry.metadata_slot_count == 0 || geometry.metadata_slot_count > 8) {
    err = "metadata_slots: допустимо от 1 до 8";
    return false;
  }
  if (geometry.logical_block_size < kSectorSize ||
      geometry.logical_block_size % kSectorSize != 0) {
    err = "logical_block_size должен быть кратен 512 байтам";
    return false;
  }

  meta.groups = groups;
  meta.block_devices = devices;
  project.image.assign(parts.size(), std::string());
  project.image_sha.assign(parts.size(), std::string());

  for (size_t i = 0; i < parts.size(); ++i) {
    PartState& part = parts[i];
    const std::string name = NameOf(part.raw.name, sizeof(part.raw.name));
    if (!ValidName(name)) {
      err = "некорректное имя раздела «" + name + "»";
      return false;
    }
    for (size_t j = 0; j < i; ++j) {
      if (NameOf(parts[j].raw.name, sizeof(parts[j].raw.name)) == name) {
        err = "имя раздела «" + name + "» указано дважды";
        return false;
      }
    }

    if (part.group.empty()) {
      part.raw.group_index = 0;
    } else {
      bool found = false;
      for (size_t g = 0; g < meta.groups.size(); ++g) {
        if (NameOf(meta.groups[g].name, sizeof(meta.groups[g].name)) == part.group) {
          part.raw.group_index = (uint32_t)g;
          found = true;
          break;
        }
      }
      if (!found) {
        err = "раздел «" + name + "» ссылается на неизвестную группу «" + part.group + "»";
        return false;
      }
    }

    part.raw.first_extent_index = (uint32_t)meta.extents.size();
    part.raw.num_extents = (uint32_t)part.extents.size();
    for (const auto& ext : part.extents) meta.extents.push_back(ext);

    meta.partitions.push_back(part.raw);
    project.image[i] = part.image;
    project.image_sha[i] = part.sha;
  }

  project.geometry = geometry;
  project.meta = meta;
  return true;
}

}  // namespace

std::string Project::ImagePath(size_t partition_index) const {
  if (partition_index >= image.size()) return std::string();
  const std::string& name = image[partition_index];
  if (name.empty()) return std::string();
  return PathJoin(base_dir, name);
}

bool WriteProject(const std::string& path, const Project& project, std::string& err) {
  std::string out;
  out += "\xEF\xBB\xBF";
  out += "# superx — раскладка динамических разделов Android (super)\n";
  out += "#\n";
  out += "# Размеры можно писать в байтах или с единицами: 65536, 64 KiB, 1.5 MiB.\n";
  out += "# После правки:   superx make этот_файл -o super.img\n";
  out += "# Проверить:      superx verify super.img --project этот_файл\n";
  out += "#\n";
  out += "superx-project 2\n\n";

  out += "[geometry]\n";
  out += "# Сколько места отведено под таблицы разделов (кратно 512 байт).\n";
  out += Str("metadata_max_size = %s\n", FormatSize(project.geometry.metadata_max_size).c_str());
  out += "# Копий метаданных: 1 — без A/B, 2 — A/B, 3 — A/B/C.\n";
  out += Str("metadata_slots = %u\n", (unsigned)project.geometry.metadata_slot_count);
  out += "# Минимальное выравнивание размеров разделов.\n";
  out += Str("logical_block_size = %s\n\n",
             FormatSize(project.geometry.logical_block_size).c_str());

  out += "[metadata]\n";
  out += "# Версия формата liblp и флаги заголовка: virtual_ab, overlays или none.\n";
  out += Str("version = 10.%u\n", (unsigned)project.meta.minor_version);
  out += Str("flags = %s\n\n", FlagText(project.meta.flags, MetadataFlags()).c_str());

  for (size_t i = 0; i < project.meta.block_devices.size(); ++i) {
    const LpBlockDeviceRaw& dev = project.meta.block_devices[i];
    out += i == 0 ? "[device]\n" : Str("[device %u]\n", (unsigned)i);
    out += "# Имя раздела super в таблице разделов устройства.\n";
    out += Str("name = %s\n", NameOf(dev.partition_name, sizeof(dev.partition_name)).c_str());
    out += "# Полный размер раздела super.\n";
    out += Str("size = %s\n", FormatSize(dev.size).c_str());
    out += "# Первый байт, доступный разделам (сразу после метаданных).\n";
    out += Str("first_data = %s\n", FormatSize(dev.first_logical_sector * kSectorSize).c_str());
    if (dev.alignment != 0) {
      out += "# Выравнивание при автоматической раскладке (--layout auto).\n";
      out += Str("alignment = %s\n", FormatSize(dev.alignment).c_str());
    }
    if (dev.alignment_offset != 0) {
      out += Str("alignment_offset = %s\n", FormatSize(dev.alignment_offset).c_str());
    }
    if (dev.flags != 0) {
      out += Str("flags = %s\n", FlagText(dev.flags, DeviceFlags()).c_str());
    }
    out += "\n";
  }

  for (size_t i = 0; i < project.meta.groups.size(); ++i) {
    const LpGroupRaw& grp = project.meta.groups[i];
    out += Str("[group %s]\n", NameOf(grp.name, sizeof(grp.name)).c_str());
    out += "# Максимальный суммарный размер разделов группы; 0 — без ограничения.\n";
    out += Str("maximum = %s\n",
               grp.maximum_size == 0 ? "0" : FormatSize(grp.maximum_size).c_str());
    if (grp.flags != 0) {
      out += Str("flags = %s\n", FlagText(grp.flags, GroupFlags()).c_str());
    }
    out += "\n";
  }

  for (size_t i = 0; i < project.meta.partitions.size(); ++i) {
    const LpPartitionRaw& part = project.meta.partitions[i];
    out += Str("[partition %s]\n", NameOf(part.name, sizeof(part.name)).c_str());
    if (part.group_index < project.meta.groups.size()) {
      out += Str("group = %s\n",
                 NameOf(project.meta.groups[part.group_index].name,
                        sizeof(project.meta.groups[part.group_index].name))
                     .c_str());
    }
    out += Str("attributes = %s\n", FlagText(part.attributes, PartitionFlags()).c_str());
    if (i < project.image.size() && !project.image[i].empty()) {
      out += Str("image = %s\n", project.image[i].c_str());
    }
    if (i < project.image_sha.size() && !project.image_sha[i].empty()) {
      out += "# sha256 содержимого раздела; обновляется командой superx refresh.\n";
      out += Str("sha256 = %s\n", project.image_sha[i].c_str());
    }
    out += "# extent = <размер> @ <физический адрес>   либо   <размер> zero\n";
    for (uint32_t e = 0; e < part.num_extents; ++e) {
      const uint64_t index = uint64_t(part.first_extent_index) + e;
      if (index >= project.meta.extents.size()) break;
      const LpExtentRaw& ext = project.meta.extents[(size_t)index];
      const uint64_t bytes = ext.num_sectors * kSectorSize;
      if (ext.target_type == kTargetLinear) {
        out += Str("extent = %s @ %s\n", FormatSize(bytes).c_str(),
                   FormatSize(ext.target_data * kSectorSize).c_str());
      } else if (ext.target_type == kTargetZero) {
        out += Str("extent = %s zero\n", FormatSize(bytes).c_str());
      } else {
        out += Str("extent = %s @ %s type=%u\n", FormatSize(bytes).c_str(),
                   FormatSize(ext.target_data * kSectorSize).c_str(),
                   (unsigned)ext.target_type);
      }
    }
    out += "\n";
  }

  return WriteWholeFile(path, out, err);
}

bool ReadProject(const std::string& path, Project& project, std::string& err) {
  bool ok = false;
  std::vector<uint8_t> raw = ReadWholeFile(path, ok, err);
  if (!ok) return false;
  std::string text(raw.begin(), raw.end());
  if (text.size() >= 3 && (uint8_t)text[0] == 0xEF && (uint8_t)text[1] == 0xBB &&
      (uint8_t)text[2] == 0xBF) {
    text.erase(0, 3);
  }

  std::string first;
  size_t pos = 0;
  while (pos <= text.size()) {
    const size_t nl = text.find('\n', pos);
    const std::string line =
        (nl == std::string::npos) ? text.substr(pos) : text.substr(pos, nl - pos);
    pos = (nl == std::string::npos) ? text.size() + 1 : nl + 1;
    const std::string trimmed = Trim(TrimComment(line));
    if (trimmed.empty()) continue;
    first = trimmed;
    break;
  }

  const bool v2 = StartsWith(first, "superx-project 2");
  const bool parsed = v2 ? ParseV2(text, project, err) : ParseV1(text, project, err);
  if (!parsed) return false;

  project.base_dir = DirName(path);
  if (project.base_dir.empty()) project.base_dir = ".";
  return true;
}

}  // namespace superx
