// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The Nexus Mods sign-in on the Mac, for the desktop preview (tests/app/dev_bridge.py) and tests/engine/test_nexus_sso.sh:
// the console's own gv_nexus.cpp behind a line each way. "<name> <json>" in, the JSON answer out.
//   gv-nexus [--server ws://127.0.0.1:port] [--ca file] [--lan address the key page is shown at]
#include <cstring>
#include <iostream>
#include <string>
#include "gv_nexus.hpp"

int main(int argc, char **argv) {
  std::string server, lan, ca = "/etc/ssl/cert.pem";
  for (int i = 1; i + 1 < argc; i += 2) {
    if (!std::strcmp(argv[i], "--server")) server = argv[i + 1];
    else if (!std::strcmp(argv[i], "--ca")) ca = argv[i + 1];
    else if (!std::strcmp(argv[i], "--lan")) lan = argv[i + 1];
  }
  gv_nexus::configure(ca, server, lan);
  for (std::string line; std::getline(std::cin, line);) {
    const auto space = line.find(' ');
    std::cout << gv_nexus::call(line.substr(0, space), space == std::string::npos ? "{}" : line.substr(space + 1)) << std::endl;
  }
}
