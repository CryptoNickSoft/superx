#pragma once

#include <string>
#include <vector>

#include "lp.h"

namespace superx {

struct Project {
  Geometry geometry;
  Meta meta;
  std::vector<std::string> image;
  std::vector<std::string> image_sha;
  std::string base_dir;

  std::string ImagePath(size_t partition_index) const;
};

bool WriteProject(const std::string& path, const Project& project, std::string& err);
bool ReadProject(const std::string& path, Project& project, std::string& err);

}  // namespace superx
