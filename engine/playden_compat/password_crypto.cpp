// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Ghost VR signs in with the QR code only. A password never reaches this app, so Playden's RSA step
// isn't carried: the one caller treats this as a refused sign-in.
#include "steam/backend/password_crypto.h"

namespace playden::steam {

std::optional<std::string> EncryptPassword(const std::string &, const std::string &, const std::string &) {
  return std::nullopt;
}

}  // namespace playden::steam
