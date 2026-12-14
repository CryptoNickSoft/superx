#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "io.h"

namespace superx {

constexpr uint32_t kGeometryMagic = 0x616c4467;
constexpr uint32_t kHeaderMagic = 0x414C5030;
constexpr uint32_t kReservedBytes = 4096;
constexpr uint32_t kGeometryBlockSize = 4096;
constexpr uint32_t kSectorSize = 512;
constexpr uint32_t kHeaderSizeV0 = 128;
constexpr uint32_t kHeaderSizeV2 = 256;
constexpr uint16_t kMajorVersion = 10;
constexpr uint16_t kMinorVersionMax = 2;
constexpr uint32_t kPartitionNameMax = 36;
constexpr uint64_t kMaxMetadataSize = 256ull * 1024;

constexpr uint32_t kAttrReadonly = 1u << 0;
constexpr uint32_t kAttrSlotSuffixed = 1u << 1;
constexpr uint32_t kAttrUpdated = 1u << 2;
constexpr uint32_t kAttrDisabled = 1u << 3;
constexpr uint32_t kAttrMaskV0 = kAttrReadonly | kAttrSlotSuffixed;
constexpr uint32_t kAttrMask = kAttrMaskV0 | kAttrUpdated | kAttrDisabled;

constexpr uint32_t kTargetLinear = 0;
constexpr uint32_t kTargetZero = 1;
constexpr uint32_t kGroupSlotSuffixed = 1u << 0;
constexpr uint32_t kBlockDeviceSlotSuffixed = 1u << 0;

#pragma pack(push, 1)
struct LpGeometryRaw {
  uint32_t magic;
  uint32_t struct_size;
  uint8_t checksum[32];
  uint32_t metadata_max_size;
  uint32_t metadata_slot_count;
  uint32_t logical_block_size;
};

struct LpTableDesc {
  uint32_t offset;
  uint32_t num_entries;
  uint32_t entry_size;
};

struct LpHeaderRaw {
  uint32_t magic;
  uint16_t major_version;
  uint16_t minor_version;
  uint32_t header_size;
  uint8_t header_checksum[32];
  uint32_t tables_size;
  uint8_t tables_checksum[32];
  LpTableDesc partitions;
  LpTableDesc extents;
  LpTableDesc groups;
  LpTableDesc block_devices;
  uint32_t flags;
  uint8_t reserved[124];
};

struct LpPartitionRaw {
  char name[36];
  uint32_t attributes;
  uint32_t first_extent_index;
  uint32_t num_extents;
  uint32_t group_index;
};

struct LpExtentRaw {
  uint64_t num_sectors;
  uint32_t target_type;
  uint64_t target_data;
  uint32_t target_source;
};

struct LpGroupRaw {
  char name[36];
  uint32_t flags;
  uint64_t maximum_size;
};

struct LpBlockDeviceRaw {
  uint64_t first_logical_sector;
  uint32_t alignment;
  uint32_t alignment_offset;
  uint64_t size;
  char partition_name[36];
  uint32_t flags;
};
#pragma pack(pop)

static_assert(sizeof(LpGeometryRaw) == 52, "geometry layout");
static_assert(sizeof(LpHeaderRaw) == 256, "metadata header layout");
static_assert(sizeof(LpPartitionRaw) == 52, "partition entry layout");
static_assert(sizeof(LpExtentRaw) == 24, "extent entry layout");
static_assert(sizeof(LpGroupRaw) == 48, "group entry layout");
static_assert(sizeof(LpBlockDeviceRaw) == 64, "block device entry layout");

struct Geometry {
  uint32_t metadata_max_size = 65536;
  uint32_t metadata_slot_count = 2;
  uint32_t logical_block_size = 4096;
};

uint64_t TotalMetadataSize(const Geometry& geometry);
uint64_t PrimaryMetadataOffset(const Geometry& geometry, uint32_t slot);
uint64_t BackupMetadataOffset(const Geometry& geometry, uint32_t slot);
uint64_t MetadataEndSector(const Geometry& geometry);

struct Meta {
  uint16_t minor_version = kMinorVersionMax;
  uint32_t flags = 0;
  uint32_t header_size = 0;
  std::vector<LpBlockDeviceRaw> block_devices;
  std::vector<LpGroupRaw> groups;
  std::vector<LpPartitionRaw> partitions;
  std::vector<LpExtentRaw> extents;
};

std::string NameOf(const char* field, size_t size);
void SetName(char* field, size_t size, const std::string& name);
bool ValidName(const std::string& name);

bool ReadGeometry(Source& src, uint64_t offset, Geometry& geometry, uint32_t& struct_size,
                  bool check, bool& checksum_ok, std::string& err);
void SerializeGeometryBlock(const Geometry& geometry, uint8_t out[kGeometryBlockSize]);

bool ReadMetadata(Source& src, const Geometry& geometry, uint64_t offset, Meta& meta, bool check,
                  bool& checksum_ok, uint32_t& serialized_size, std::string& err);
bool SerializeMetadata(const Meta& meta, std::vector<uint8_t>& out, std::string& err);

uint64_t PartitionSizeBytes(const Meta& meta, size_t partition_index);
std::string AttributesText(uint32_t attributes);
std::string TargetTypeText(uint32_t type);

void ValidateMetadata(const Meta& meta, const Geometry& geometry, uint64_t device_size,
                      std::vector<std::string>& problems);

}  // namespace superx
