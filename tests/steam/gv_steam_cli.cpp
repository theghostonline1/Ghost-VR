// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// engine/gv_steam.cpp against the real Steam from the Mac, as far as it goes with nobody signed in:
// reaches the sign-in service and draws a QR code. Prints the code's size, never the link.
//   gv_steam_cli <empty folder> <CA bundle>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

#include "gv_steam.hpp"

int main(int argc, char **argv) {
  if (argc != 3) return 2;
  gv_steam::configure(argv[1], argv[2]);
  std::printf("status %s\n", gv_steam::call("steam.status", "{}").c_str());
  gv_steam::call("steam.qr.start", "{}");
  for (int i = 0; i < 300; i++) {
    const std::string reply = gv_steam::call("steam.qr.poll", "{}");
    if (reply.find("\"error\"") != std::string::npos) { std::printf("%s\n", reply.c_str()); return 1; }
    const auto size = reply.find("\"size\":");
    if (size != std::string::npos) {
      std::printf("qr code drawn, size %d\n", std::atoi(reply.c_str() + size + 7));
      gv_steam::call("steam.qr.stop", "{}");
      return 0;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  std::printf("no code in 30 s\n");
  return 1;
}
