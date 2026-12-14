#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <cstdio>
#include <string>
#include <vector>

#include "commands.h"
#include "util.h"

namespace {

bool OwnsConsole() {
  DWORD processes[4] = {0, 0, 0, 0};
  return GetConsoleProcessList(processes, 4) == 1;
}

void WaitForKey() {
  std::fputs("\nНажмите Enter, чтобы закрыть окно...", stdout);
  std::fflush(stdout);
  int c = 0;
  while ((c = std::getchar()) != '\n' && c != EOF) {
  }
}

}  // namespace

int main() {
  superx::InitConsole();

  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  std::vector<std::string> args;
  if (argv != nullptr) {
    for (int i = 1; i < argc; ++i) args.push_back(superx::WideToUtf8(argv[i]));
    LocalFree(argv);
  }

  if (args.empty()) {
    superx::PrintHelp();
    if (OwnsConsole()) WaitForKey();
    return 2;
  }

  const std::string command = superx::ToLower(args[0]);
  const std::vector<std::string> rest(args.begin() + 1, args.end());

  if (command == "help" || command == "--help" || command == "-h" || command == "/?") {
    superx::PrintHelp();
    return 0;
  }
  if (command == "version" || command == "--version" || command == "-v") {
    superx::PrintVersion();
    return 0;
  }
  if (command == "dump" || command == "info") return superx::CmdDump(rest);
  if (command == "unpack") return superx::CmdUnpack(rest);
  if (command == "make" || command == "pack" || command == "build") return superx::CmdMake(rest);
  if (command == "verify" || command == "check") return superx::CmdVerify(rest);
  if (command == "refresh" || command == "rehash" || command == "update")
    return superx::CmdRefresh(rest);
  if (command == "join" || command == "concat" || command == "merge") return superx::CmdJoin(rest);
  if (command == "split" || command == "parts") return superx::CmdSplit(rest);
  if (command == "remove" || command == "rm" || command == "delete")
    return superx::CmdRemove(rest);
  if (command == "extract" || command == "get") return superx::CmdExtract(rest);
  if (command == "doctor" || command == "env") return superx::CmdDoctor(rest);
  if (command == "selftest") return superx::CmdSelftest(rest);

  superx::PrintErr("неизвестная команда: " + args[0]);
  superx::PrintHelp();
  return 2;
}
