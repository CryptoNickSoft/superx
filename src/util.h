#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace superx {

std::string WideToUtf8(const std::wstring& s);
std::wstring Utf8ToWide(const std::string& s);
std::string Str(const char* fmt, ...);

void InitConsole();
void Print(const std::string& text);
void PrintLine(const std::string& text);
void PrintErr(const std::string& text);

bool ParseU64(const std::string& text, uint64_t& out);
bool ParseSize(const std::string& text, uint64_t& out);
std::string FormatSize(uint64_t bytes);
bool ParseU32(const std::string& text, uint32_t& out);
std::string Hex(const uint8_t* data, size_t len);
bool ParseHexBytes(const std::string& text, uint8_t* out, size_t len);

uint64_t AlignUp(uint64_t value, uint64_t align);

std::string HumanSize(uint64_t bytes);
std::string Trim(const std::string& s);
std::string ToLower(std::string s);
bool StartsWith(const std::string& s, const std::string& prefix);

bool FileExists(const std::string& path);
bool DeleteFileAt(const std::string& path);
std::vector<std::string> ListDirectory(const std::string& dir);
std::string PathJoin(const std::string& a, const std::string& b);
std::string DirName(const std::string& path);
std::string BaseName(const std::string& path);
bool IsAbsPath(const std::string& path);
std::string NormalizePath(const std::string& path);
bool MakeDirs(const std::string& path);
std::string TempDirPath();

std::vector<uint8_t> ReadWholeFile(const std::string& path, bool& ok, std::string& err);
bool WriteWholeFile(const std::string& path, const std::string& data, std::string& err);

}  // namespace superx
