#pragma once

#include <string>
#include <vector>

namespace superx {

extern const char* kVersion;

int CmdDump(const std::vector<std::string>& args);
int CmdUnpack(const std::vector<std::string>& args);
int CmdMake(const std::vector<std::string>& args);
int CmdVerify(const std::vector<std::string>& args);
int CmdRefresh(const std::vector<std::string>& args);
int CmdJoin(const std::vector<std::string>& args);
int CmdSplit(const std::vector<std::string>& args);
int CmdRemove(const std::vector<std::string>& args);
int CmdExtract(const std::vector<std::string>& args);
int CmdDoctor(const std::vector<std::string>& args);
int CmdSelftest(const std::vector<std::string>& args);

void PrintHelp();
void PrintVersion();

}  // namespace superx
