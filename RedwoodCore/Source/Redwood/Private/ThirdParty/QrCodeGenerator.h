/*
 * QR Code generator library, reduced to byte mode and ported to this file from
 * the TypeScript version.
 *
 * Copyright (c) Project Nayuki. (MIT License)
 * https://www.nayuki.io/page/qr-code-generator-library
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of
 * this software and associated documentation files (the "Software"), to deal in
 * the Software without restriction, including without limitation the rights to
 * use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of
 * the Software, and to permit persons to whom the Software is furnished to do so,
 * subject to the following conditions:
 * - The above copyright notice and this permission notice shall be included in
 *   all copies or substantial portions of the Software.
 * - The Software is provided "as is", without warranty of any kind, express or
 *   implied, including but not limited to the warranties of merchantability,
 *   fitness for a particular purpose and noninfringement. In no event shall the
 *   authors or copyright holders be liable for any claim, damages or other
 *   liability, whether in an action of contract, tort or otherwise, arising from,
 *   out of or in connection with the Software or the use or other dealings in the
 *   Software.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

// Only uses the standard library, so it can be tested outside of the engine.
namespace RedwoodQrCode {

  // How much of the code can be unreadable: about 7%, 15%, 25%, and 30%
  enum class EErrorCorrection : uint8_t { Low, Medium, Quartile, High };

  constexpr int MinVersion = 1;
  constexpr int MaxVersion = 40;

  struct FQrCode {
    // From 1 to 40; the size is `Version * 4 + 17`
    int Version = 0;
    int Size = 0;
    EErrorCorrection ErrorCorrection = EErrorCorrection::Low;
    // Row by row, 1 is dark
    std::vector<uint8_t> Modules;
  };

  // Uses the smallest version that fits, and then the highest error correction
  // level that fits in it. Returns false if the data is too long.
  bool Encode(
    const uint8_t *Data,
    size_t Length,
    EErrorCorrection MinErrorCorrection,
    FQrCode &OutCode
  );

} // namespace RedwoodQrCode
