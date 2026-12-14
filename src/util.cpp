#include "util.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace superx {

std::string WideToUtf8(const std::wstring& s) {
  if (s.empty()) return std::string();
  int need = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
  if (need <= 0) return std::string();
  std::string out((size_t)need, '\0');
  WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), &out[0], need, nullptr, nullptr);
  return out;
}

std::wstring Utf8ToWide(const std::string& s) {
  if (s.empty()) return std::wstring();
  int need = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
  if (need <= 0) return std::wstring();
  std::wstring out((size_t)need, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &out[0], need);
  return out;
}

std::string Str(const char* fmt, ...) {
  char stack_buf[1024];
  va_list args;
  va_start(args, fmt);
  va_list copy;
  va_copy(copy, args);
  int n = vsnprintf(stack_buf, sizeof(stack_buf), fmt, args);
  va_end(args);
  if (n < 0) {
    va_end(copy);
    return std::string();
  }
  if ((size_t)n < sizeof(stack_buf)) {
    va_end(copy);
    return std::string(stack_buf, (size_t)n);
  }
  std::string out((size_t)n + 1, '\0');
  vsnprintf(&out[0], out.size(), fmt, copy);
  va_end(copy);
  out.resize((size_t)n);
  return out;
}

void InitConsole() {
  SetConsoleOutputCP(CP_UTF8);
  SetConsoleCP(CP_UTF8);
}

bool StdoutIsConsole() {
  DWORD mode = 0;
  return GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), &mode) != 0;
}

namespace {

void WriteToConsole(HANDLE handle, FILE* file, const std::string& text) {
  DWORD mode = 0;
  if (!GetConsoleMode(handle, &mode)) {
    std::fwrite(text.data(), 1, text.size(), file);
    std::fflush(file);
    return;
  }

  const std::wstring wide = Utf8ToWide(text);
  std::wstring out;
  out.reserve(wide.size() + 16);
  for (size_t i = 0; i < wide.size(); ++i) {
    if (wide[i] == L'\n' && (i == 0 || wide[i - 1] != L'\r')) out.push_back(L'\r');
    out.push_back(wide[i]);
  }

  size_t offset = 0;
  while (offset < out.size()) {
    DWORD chunk = (DWORD)std::min<size_t>(out.size() - offset, 8192);
    DWORD written = 0;
    if (!WriteConsoleW(handle, out.data() + offset, chunk, &written, nullptr) || written == 0) {
      if (offset == 0) {
        std::fwrite(text.data(), 1, text.size(), file);
        std::fflush(file);
      }
      return;
    }
    offset += written;
  }
}

}  // namespace

void Print(const std::string& text) {
  WriteToConsole(GetStdHandle(STD_OUTPUT_HANDLE), stdout, text);
}

void PrintLine(const std::string& text) {
  Print(text);
  Print("\n");
}

void PrintErr(const std::string& text) {
  std::fflush(stdout);
  WriteToConsole(GetStdHandle(STD_ERROR_HANDLE), stderr, text + "\n");
  std::fflush(stderr);
}

bool ParseU64(const std::string& text, uint64_t& out) {
  std::string s = Trim(text);
  if (s.empty()) return false;
  int base = 10;
  size_t i = 0;
  bool negative = false;
  if (s[0] == '+') {
    i = 1;
  } else if (s[0] == '-') {
    negative = true;
    i = 1;
  }
  if (i + 1 < s.size() && s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X')) {
    base = 16;
    i += 2;
  }
  uint64_t value = 0;
  size_t digits = 0;
  for (; i < s.size(); ++i) {
    char c = s[i];
    int d;
    if (c >= '0' && c <= '9') {
      d = c - '0';
    } else if (base == 16 && c >= 'a' && c <= 'f') {
      d = c - 'a' + 10;
    } else if (base == 16 && c >= 'A' && c <= 'F') {
      d = c - 'A' + 10;
    } else {
      break;
    }
    if (value > (~uint64_t(0) - uint64_t(d)) / uint64_t(base)) return false;
    value = value * uint64_t(base) + uint64_t(d);
    ++digits;
  }
  if (digits == 0) return false;
  while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
  if (i < s.size()) {
    if (base != 10) return false;
    char c = s[i];
    unsigned shift = 0;
    switch (c) {
      case 'k':
      case 'K':
        shift = 10;
        break;
      case 'm':
      case 'M':
        shift = 20;
        break;
      case 'g':
      case 'G':
        shift = 30;
        break;
      case 't':
      case 'T':
        shift = 40;
        break;
      default:
        return false;
    }
    ++i;
    if (i < s.size() && (s[i] == 'i' || s[i] == 'I')) ++i;
    if (i < s.size() && (s[i] == 'b' || s[i] == 'B')) ++i;
    if (i != s.size()) return false;
    if (value > (~uint64_t(0) >> shift)) return false;
    value <<= shift;
  }
  if (negative) return false;
  out = value;
  return true;
}

bool ParseU32(const std::string& text, uint32_t& out) {
  uint64_t v = 0;
  if (!ParseU64(text, v)) return false;
  if (v > 0xFFFFFFFFull) return false;
  out = (uint32_t)v;
  return true;
}

bool ParseSize(const std::string& text, uint64_t& out) {
  const std::string s = Trim(text);
  if (s.empty()) return false;
  if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) return ParseU64(s, out);

  size_t i = 0;
  uint64_t whole = 0;
  size_t digits = 0;
  while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
    const uint64_t d = uint64_t(s[i] - '0');
    if (whole > (~uint64_t(0) - d) / 10) return false;
    whole = whole * 10 + d;
    ++i;
    ++digits;
  }
  if (digits == 0) return false;

  uint64_t frac = 0;
  uint64_t scale = 1;
  if (i < s.size() && s[i] == '.') {
    ++i;
    size_t frac_digits = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
      if (scale > 1000000) return false;
      frac = frac * 10 + uint64_t(s[i] - '0');
      scale *= 10;
      ++i;
      ++frac_digits;
    }
    if (frac_digits == 0) return false;
  }

  while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;

  uint64_t mult = 1;
  if (i < s.size()) {
    char c = s[i];
    if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    switch (c) {
      case 'b': mult = 1; break;
      case 'k': mult = 1ull << 10; break;
      case 'm': mult = 1ull << 20; break;
      case 'g': mult = 1ull << 30; break;
      case 't': mult = 1ull << 40; break;
      default: return false;
    }
    ++i;
    if (mult > 1 && i < s.size() && (s[i] == 'i' || s[i] == 'I')) ++i;
    if (i < s.size() && (s[i] == 'b' || s[i] == 'B')) ++i;
  }

  while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
  if (i != s.size()) return false;

  if (whole > (~uint64_t(0)) / mult) return false;
  uint64_t total = whole * mult;
  if (frac != 0) {
    if (mult > (~uint64_t(0)) / frac) return false;
    const uint64_t numerator = frac * mult;
    if (numerator % scale != 0) return false;
    const uint64_t extra = numerator / scale;
    if (total > (~uint64_t(0)) - extra) return false;
    total += extra;
  }
  out = total;
  return true;
}

std::string FormatSize(uint64_t bytes) {
  if (bytes == 0) return "0 B";
  if (bytes < 1024) return Str("%llu B", (unsigned long long)bytes);

  struct Unit {
    uint64_t mul;
    const char* name;
  };
  static const Unit kUnits[] = {
      {1ull << 40, "TiB"}, {1ull << 30, "GiB"}, {1ull << 20, "MiB"}, {1ull << 10, "KiB"}};

  for (const auto& unit : kUnits) {
    if (bytes >= unit.mul && bytes % unit.mul == 0) {
      return Str("%llu %s", (unsigned long long)(bytes / unit.mul), unit.name);
    }
  }
  for (const auto& unit : kUnits) {
    if (bytes >= unit.mul / 2 && bytes % (unit.mul / 2) == 0) {
      return Str("%llu.5 %s", (unsigned long long)(bytes / unit.mul), unit.name);
    }
  }
  return Str("%llu B", (unsigned long long)bytes);
}

std::string Hex(const uint8_t* data, size_t len) {
  static const char* kDigits = "0123456789abcdef";
  std::string out;
  out.resize(len * 2);
  for (size_t i = 0; i < len; ++i) {
    out[i * 2] = kDigits[data[i] >> 4];
    out[i * 2 + 1] = kDigits[data[i] & 0xF];
  }
  return out;
}

bool ParseHexBytes(const std::string& text, uint8_t* out, size_t len) {
  if (text.size() != len * 2) return false;
  for (size_t i = 0; i < len; ++i) {
    int hi = -1, lo = -1;
    char a = text[i * 2], b = text[i * 2 + 1];
    if (a >= '0' && a <= '9') hi = a - '0';
    else if (a >= 'a' && a <= 'f') hi = a - 'a' + 10;
    else if (a >= 'A' && a <= 'F') hi = a - 'A' + 10;
    if (b >= '0' && b <= '9') lo = b - '0';
    else if (b >= 'a' && b <= 'f') lo = b - 'a' + 10;
    else if (b >= 'A' && b <= 'F') lo = b - 'A' + 10;
    if (hi < 0 || lo < 0) return false;
    out[i] = uint8_t((hi << 4) | lo);
  }
  return true;
}

uint64_t AlignUp(uint64_t value, uint64_t align) {
  if (align == 0) return value;
  uint64_t rem = value % align;
  return rem == 0 ? value : value + (align - rem);
}

std::string HumanSize(uint64_t bytes) {
  static const char* kUnits[] = {"B", "KiB", "MiB", "GiB", "TiB", "PiB"};
  double v = (double)bytes;
  int unit = 0;
  while (v >= 1024.0 && unit < 5) {
    v /= 1024.0;
    ++unit;
  }
  if (unit == 0) return Str("%llu B", (unsigned long long)bytes);
  return Str("%.2f %s", v, kUnits[unit]);
}

std::string Trim(const std::string& s) {
  size_t b = 0, e = s.size();
  while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
  while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
  return s.substr(b, e - b);
}

std::string ToLower(std::string s) {
  for (char& c : s) {
    if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
  }
  return s;
}

bool StartsWith(const std::string& s, const std::string& prefix) {
  return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

bool FileExists(const std::string& path) {
  DWORD attr = GetFileAttributesW(Utf8ToWide(path).c_str());
  return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool DeleteFileAt(const std::string& path) {
  return DeleteFileW(Utf8ToWide(path).c_str()) != 0;
}

std::vector<std::string> ListDirectory(const std::string& dir) {
  std::vector<std::string> names;
  WIN32_FIND_DATAW data;
  HANDLE handle = FindFirstFileW(Utf8ToWide(PathJoin(dir, "*")).c_str(), &data);
  if (handle == INVALID_HANDLE_VALUE) return names;
  do {
    if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) continue;
    names.push_back(WideToUtf8(data.cFileName));
  } while (FindNextFileW(handle, &data));
  FindClose(handle);
  return names;
}

bool GetVolumeInfo(const std::string& path, std::string& fs_name, uint64_t& free_bytes,
                   uint64_t& total_bytes, std::string& err) {
  wchar_t full[32768];
  DWORD n = GetFullPathNameW(Utf8ToWide(path).c_str(), 32768, full, nullptr);
  if (n == 0 || n >= 32768) {
    err = "не удалось определить полный путь: " + path;
    return false;
  }
  if (n < 3 || full[1] != L':') {
    err = "не удалось определить диск для пути: " + path;
    return false;
  }
  const std::wstring root(full, 3);
  wchar_t fs[MAX_PATH + 1] = {0};
  DWORD flags = 0;
  DWORD max_component = 0;
  if (!GetVolumeInformationW(root.c_str(), nullptr, 0, nullptr, &max_component, &flags, fs,
                             MAX_PATH + 1)) {
    err = "не удалось получить сведения о томе: " + path;
    return false;
  }
  fs_name = WideToUtf8(fs);
  ULARGE_INTEGER free_li{};
  ULARGE_INTEGER total_li{};
  if (!GetDiskFreeSpaceExW(root.c_str(), &free_li, &total_li, nullptr)) {
    err = "не удалось узнать свободное место: " + path;
    return false;
  }
  free_bytes = free_li.QuadPart;
  total_bytes = total_li.QuadPart;
  return true;
}

std::string PathJoin(const std::string& a, const std::string& b) {
  if (a.empty()) return b;
  if (IsAbsPath(b)) return b;
  char last = a[a.size() - 1];
  if (last == '\\' || last == '/') return a + b;
  return a + "\\" + b;
}

std::string DirName(const std::string& path) {
  size_t pos = path.find_last_of("\\/");
  if (pos == std::string::npos) return std::string();
  if (pos == 2 && path.size() > 2 && path[1] == ':') return path.substr(0, 3);
  return path.substr(0, pos);
}

std::string BaseName(const std::string& path) {
  size_t pos = path.find_last_of("\\/");
  if (pos == std::string::npos) return path;
  return path.substr(pos + 1);
}

bool IsAbsPath(const std::string& path) {
  if (path.size() >= 2 && path[1] == ':') return true;
  if (!path.empty() && (path[0] == '\\' || path[0] == '/')) return true;
  return false;
}

std::string NormalizePath(const std::string& path) {
  std::string out;
  out.reserve(path.size());
  for (char c : path) out.push_back(c == '/' ? '\\' : c);
  return out;
}

bool MakeDirs(const std::string& path) {
  if (path.empty()) return true;
  std::string normalized = NormalizePath(path);
  if (FileExists(normalized)) return false;
  std::wstring wide = Utf8ToWide(normalized);
  std::wstring prefix;
  size_t start = 0;
  if (wide.size() >= 2 && wide[1] == L':') start = 2;
  if (start < wide.size() && wide[start] == L'\\') ++start;
  for (size_t i = start; i <= wide.size(); ++i) {
    if (i == wide.size() || wide[i] == L'\\') {
      if (i == 0) continue;
      std::wstring part = wide.substr(0, i);
      if (!part.empty()) {
        if (!CreateDirectoryW(part.c_str(), nullptr)) {
          DWORD e = GetLastError();
          if (e != ERROR_ALREADY_EXISTS) {
            if (e == ERROR_PATH_NOT_FOUND && i < wide.size()) continue;
            return false;
          }
        }
      }
    }
  }
  DWORD attr = GetFileAttributesW(wide.c_str());
  return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

std::string TempDirPath() {
  wchar_t buf[MAX_PATH + 1];
  DWORD n = GetTempPathW(MAX_PATH, buf);
  if (n == 0) return std::string(".");
  std::wstring dir(buf, n);
  while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
  return WideToUtf8(dir);
}

std::vector<uint8_t> ReadWholeFile(const std::string& path, bool& ok, std::string& err) {
  std::vector<uint8_t> data;
  HANDLE h = CreateFileW(Utf8ToWide(path).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    ok = false;
    err = "не удалось открыть файл: " + path;
    return data;
  }
  LARGE_INTEGER li;
  if (!GetFileSizeEx(h, &li) || li.QuadPart < 0) {
    CloseHandle(h);
    ok = false;
    err = "не удалось определить размер: " + path;
    return data;
  }
  data.resize((size_t)li.QuadPart);
  size_t done = 0;
  while (done < data.size()) {
    size_t left = data.size() - done;
    DWORD chunk = (DWORD)(left > (1u << 30) ? (1u << 30) : left);
    DWORD got = 0;
    if (!ReadFile(h, data.data() + done, chunk, &got, nullptr) || got == 0) {
      CloseHandle(h);
      ok = false;
      err = "ошибка чтения: " + path;
      return data;
    }
    done += got;
  }
  CloseHandle(h);
  ok = true;
  return data;
}

bool WriteWholeFile(const std::string& path, const std::string& data, std::string& err) {
  HANDLE h = CreateFileW(Utf8ToWide(path).c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    err = "не удалось создать файл: " + path;
    return false;
  }
  size_t done = 0;
  while (done < data.size()) {
    size_t left = data.size() - done;
    DWORD chunk = (DWORD)(left > (1u << 30) ? (1u << 30) : left);
    DWORD written = 0;
    if (!WriteFile(h, data.data() + done, chunk, &written, nullptr) || written == 0) {
      CloseHandle(h);
      err = "ошибка записи: " + path;
      return false;
    }
    done += written;
  }
  CloseHandle(h);
  return true;
}

}  // namespace superx
