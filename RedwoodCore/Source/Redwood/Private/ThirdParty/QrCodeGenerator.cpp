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

#include "QrCodeGenerator.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cstdlib>

namespace RedwoodQrCode {

  using FBytes = std::vector<uint8_t>;

  // By error correction level and version; index 0 is unused
  static const int8_t EccCodewordsPerBlock[4][41] = {
    // clang-format off
  {-1, 7, 10, 15, 20, 26, 18, 20, 24, 30, 18, 20, 24, 26, 30, 22, 24, 28, 30, 28, 28, 28, 28, 30, 30, 26, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
  {-1, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30, 22, 22, 24, 24, 28, 28, 26, 26, 26, 26, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28},
  {-1, 13, 22, 18, 26, 18, 24, 18, 22, 20, 24, 28, 26, 24, 20, 30, 24, 28, 28, 26, 30, 28, 30, 30, 30, 30, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
  {-1, 17, 28, 22, 16, 22, 28, 26, 26, 24, 28, 24, 28, 22, 24, 24, 30, 28, 28, 26, 28, 30, 24, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
    // clang-format on
  };

  static const int8_t NumErrorCorrectionBlocks[4][41] = {
    // clang-format off
  {-1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 4, 4, 4, 4, 4, 6, 6, 6, 6, 7, 8, 8, 9, 9, 10, 12, 12, 12, 13, 14, 15, 16, 17, 18, 19, 19, 20, 21, 22, 24, 25},
  {-1, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5, 8, 9, 9, 10, 10, 11, 13, 14, 16, 17, 17, 18, 20, 21, 23, 25, 26, 28, 29, 31, 33, 35, 37, 38, 40, 43, 45, 47, 49},
  {-1, 1, 1, 2, 2, 4, 4, 6, 6, 8, 8, 8, 10, 12, 16, 12, 17, 16, 18, 21, 20, 23, 23, 25, 27, 29, 34, 34, 35, 38, 40, 43, 45, 48, 51, 53, 56, 59, 62, 65, 68},
  {-1, 1, 1, 2, 4, 4, 4, 5, 6, 8, 8, 11, 11, 16, 16, 18, 16, 19, 21, 25, 25, 25, 34, 30, 32, 35, 37, 40, 42, 45, 48, 51, 54, 57, 60, 63, 66, 70, 74, 77, 81},
    // clang-format on
  };

  // The data bits of a version, without the function modules
  static int GetNumRawDataModules(int Version) {
    int Result = (16 * Version + 128) * Version + 64;
    if (Version >= 2) {
      const int NumAlign = Version / 7 + 2;
      Result -= (25 * NumAlign - 10) * NumAlign - 55;
      if (Version >= 7) {
        Result -= 36;
      }
    }
    return Result;
  }

  static int GetNumDataCodewords(int Version, EErrorCorrection Ecc) {
    const int Level = static_cast<int>(Ecc);
    return GetNumRawDataModules(Version) / 8 -
      EccCodewordsPerBlock[Level][Version] *
      NumErrorCorrectionBlocks[Level][Version];
  }

  // The product in the field GF(2^8/0x11D)
  static uint8_t ReedSolomonMultiply(uint8_t X, uint8_t Y) {
    int Z = 0;
    for (int i = 7; i >= 0; i--) {
      Z = (Z << 1) ^ ((Z >> 7) * 0x11D);
      Z ^= ((Y >> i) & 1) * X;
    }
    return static_cast<uint8_t>(Z);
  }

  static FBytes ReedSolomonComputeDivisor(int Degree) {
    FBytes Result(static_cast<size_t>(Degree), 0);
    Result.back() = 1;
    uint8_t Root = 1;
    for (int i = 0; i < Degree; i++) {
      for (size_t j = 0; j < Result.size(); j++) {
        Result[j] = ReedSolomonMultiply(Result[j], Root);
        if (j + 1 < Result.size()) {
          Result[j] ^= Result[j + 1];
        }
      }
      Root = ReedSolomonMultiply(Root, 2);
    }
    return Result;
  }

  static FBytes ReedSolomonComputeRemainder(
    const FBytes &Data, const FBytes &Divisor
  ) {
    FBytes Result(Divisor.size(), 0);
    for (const uint8_t Byte : Data) {
      const uint8_t Factor = static_cast<uint8_t>(Byte ^ Result.front());
      Result.erase(Result.begin());
      Result.push_back(0);
      for (size_t i = 0; i < Result.size(); i++) {
        Result[i] ^= ReedSolomonMultiply(Divisor[i], Factor);
      }
    }
    return Result;
  }

  class FQrCodeBuilder {
  public:
    FQrCodeBuilder(FQrCode &InCode) : Code(InCode), Size(InCode.Size) {
      const size_t NumModules = static_cast<size_t>(Size) * Size;
      Code.Modules.assign(NumModules, 0);
      IsFunction.assign(NumModules, 0);
    }

    void Build(const FBytes &DataCodewords) {
      DrawFunctionPatterns();
      DrawCodewords(AddEccAndInterleave(DataCodewords));

      // Use the mask that is the easiest to read
      int BestMask = 0;
      long MinPenalty = LONG_MAX;
      for (int Mask = 0; Mask < 8; Mask++) {
        ApplyMask(Mask);
        DrawFormatBits(Mask);
        const long Penalty = GetPenaltyScore();
        if (Penalty < MinPenalty) {
          BestMask = Mask;
          MinPenalty = Penalty;
        }
        // Applying a mask twice undoes it
        ApplyMask(Mask);
      }
      ApplyMask(BestMask);
      DrawFormatBits(BestMask);
    }

  private:
    using FRunHistory = std::array<int, 7>;

    static constexpr int PenaltyN1 = 3;
    static constexpr int PenaltyN2 = 3;
    static constexpr int PenaltyN3 = 40;
    static constexpr int PenaltyN4 = 10;

    FQrCode &Code;
    const int Size;
    // The modules that aren't masked
    std::vector<uint8_t> IsFunction;

    size_t GetIndex(int X, int Y) const {
      return static_cast<size_t>(Y) * Size + X;
    }

    bool IsDark(int X, int Y) const {
      return Code.Modules[GetIndex(X, Y)] != 0;
    }

    static bool GetBit(long Value, int Index) {
      return ((Value >> Index) & 1) != 0;
    }

    void SetFunctionModule(int X, int Y, bool bDark) {
      Code.Modules[GetIndex(X, Y)] = bDark ? 1 : 0;
      IsFunction[GetIndex(X, Y)] = 1;
    }

    void DrawFunctionPatterns() {
      for (int i = 0; i < Size; i++) {
        SetFunctionModule(6, i, i % 2 == 0);
        SetFunctionModule(i, 6, i % 2 == 0);
      }

      DrawFinderPattern(3, 3);
      DrawFinderPattern(Size - 4, 3);
      DrawFinderPattern(3, Size - 4);

      const std::vector<int> Positions = GetAlignmentPatternPositions();
      const size_t NumAlign = Positions.size();
      for (size_t i = 0; i < NumAlign; i++) {
        for (size_t j = 0; j < NumAlign; j++) {
          // Not on the three finder corners
          const bool bOnFinder = (i == 0 && j == 0) ||
            (i == 0 && j == NumAlign - 1) || (i == NumAlign - 1 && j == 0);
          if (!bOnFinder) {
            DrawAlignmentPattern(Positions[i], Positions[j]);
          }
        }
      }

      // Reserves the modules; the real mask comes later
      DrawFormatBits(0);
      DrawVersion();
    }

    void DrawFormatBits(int Mask) {
      static const int LevelBits[4] = {1, 0, 3, 2};
      const int Data =
        (LevelBits[static_cast<int>(Code.ErrorCorrection)] << 3) | Mask;
      int Remainder = Data;
      for (int i = 0; i < 10; i++) {
        Remainder = (Remainder << 1) ^ ((Remainder >> 9) * 0x537);
      }
      const int Bits = ((Data << 10) | Remainder) ^ 0x5412;

      for (int i = 0; i <= 5; i++) {
        SetFunctionModule(8, i, GetBit(Bits, i));
      }
      SetFunctionModule(8, 7, GetBit(Bits, 6));
      SetFunctionModule(8, 8, GetBit(Bits, 7));
      SetFunctionModule(7, 8, GetBit(Bits, 8));
      for (int i = 9; i < 15; i++) {
        SetFunctionModule(14 - i, 8, GetBit(Bits, i));
      }

      for (int i = 0; i < 8; i++) {
        SetFunctionModule(Size - 1 - i, 8, GetBit(Bits, i));
      }
      for (int i = 8; i < 15; i++) {
        SetFunctionModule(8, Size - 15 + i, GetBit(Bits, i));
      }
      SetFunctionModule(8, Size - 8, true);
    }

    void DrawVersion() {
      if (Code.Version < 7) {
        return;
      }
      int Remainder = Code.Version;
      for (int i = 0; i < 12; i++) {
        Remainder = (Remainder << 1) ^ ((Remainder >> 11) * 0x1F25);
      }
      const long Bits = (static_cast<long>(Code.Version) << 12) | Remainder;
      for (int i = 0; i < 18; i++) {
        const int A = Size - 11 + i % 3;
        const int B = i / 3;
        SetFunctionModule(A, B, GetBit(Bits, i));
        SetFunctionModule(B, A, GetBit(Bits, i));
      }
    }

    void DrawFinderPattern(int CenterX, int CenterY) {
      for (int DeltaY = -4; DeltaY <= 4; DeltaY++) {
        for (int DeltaX = -4; DeltaX <= 4; DeltaX++) {
          const int Distance = std::max(std::abs(DeltaX), std::abs(DeltaY));
          const int X = CenterX + DeltaX;
          const int Y = CenterY + DeltaY;
          if (0 <= X && X < Size && 0 <= Y && Y < Size) {
            SetFunctionModule(X, Y, Distance != 2 && Distance != 4);
          }
        }
      }
    }

    void DrawAlignmentPattern(int CenterX, int CenterY) {
      for (int DeltaY = -2; DeltaY <= 2; DeltaY++) {
        for (int DeltaX = -2; DeltaX <= 2; DeltaX++) {
          SetFunctionModule(
            CenterX + DeltaX,
            CenterY + DeltaY,
            std::max(std::abs(DeltaX), std::abs(DeltaY)) != 1
          );
        }
      }
    }

    std::vector<int> GetAlignmentPatternPositions() const {
      std::vector<int> Result;
      if (Code.Version == 1) {
        return Result;
      }
      const int NumAlign = Code.Version / 7 + 2;
      const int Divisor = NumAlign * 2 - 2;
      const int Step = Code.Version == 32
        ? 26
        : (Code.Version * 4 + 4 + Divisor - 1) / Divisor * 2;
      for (int i = 0, Position = Size - 7; i < NumAlign - 1; i++) {
        Result.insert(Result.begin(), Position);
        Position -= Step;
      }
      Result.insert(Result.begin(), 6);
      return Result;
    }

    FBytes AddEccAndInterleave(const FBytes &Data) const {
      const int Level = static_cast<int>(Code.ErrorCorrection);
      const int NumBlocks = NumErrorCorrectionBlocks[Level][Code.Version];
      const int BlockEccLength = EccCodewordsPerBlock[Level][Code.Version];
      const int RawCodewords = GetNumRawDataModules(Code.Version) / 8;
      const int NumShortBlocks = NumBlocks - RawCodewords % NumBlocks;
      const int ShortBlockLength = RawCodewords / NumBlocks;
      const int ShortDataLength = ShortBlockLength - BlockEccLength;

      std::vector<FBytes> Blocks;
      const FBytes Divisor = ReedSolomonComputeDivisor(BlockEccLength);
      for (int i = 0, Offset = 0; i < NumBlocks; i++) {
        const int DataLength = ShortDataLength + (i < NumShortBlocks ? 0 : 1);
        FBytes Block(Data.begin() + Offset, Data.begin() + Offset + DataLength);
        Offset += DataLength;
        const FBytes Ecc = ReedSolomonComputeRemainder(Block, Divisor);
        if (i < NumShortBlocks) {
          // Padding, which is skipped below
          Block.push_back(0);
        }
        Block.insert(Block.end(), Ecc.begin(), Ecc.end());
        Blocks.push_back(std::move(Block));
      }

      FBytes Result;
      Result.reserve(static_cast<size_t>(RawCodewords));
      for (int i = 0; i <= ShortBlockLength; i++) {
        for (int j = 0; j < NumBlocks; j++) {
          if (i != ShortDataLength || j >= NumShortBlocks) {
            Result.push_back(Blocks[j][i]);
          }
        }
      }
      return Result;
    }

    // In a zigzag from the bottom right
    void DrawCodewords(const FBytes &Data) {
      size_t Bit = 0;
      for (int Right = Size - 1; Right >= 1; Right -= 2) {
        if (Right == 6) {
          Right = 5;
        }
        const bool bUpward = ((Right + 1) & 2) == 0;
        for (int Vertical = 0; Vertical < Size; Vertical++) {
          for (int j = 0; j < 2; j++) {
            const int X = Right - j;
            const int Y = bUpward ? Size - 1 - Vertical : Vertical;
            if (!IsFunction[GetIndex(X, Y)] && Bit < Data.size() * 8) {
              Code.Modules[GetIndex(X, Y)] =
                GetBit(Data[Bit >> 3], 7 - static_cast<int>(Bit & 7)) ? 1 : 0;
              Bit++;
            }
          }
        }
      }
    }

    void ApplyMask(int Mask) {
      for (int Y = 0; Y < Size; Y++) {
        for (int X = 0; X < Size; X++) {
          bool bInvert = false;
          switch (Mask) {
            case 0:
              bInvert = (X + Y) % 2 == 0;
              break;
            case 1:
              bInvert = Y % 2 == 0;
              break;
            case 2:
              bInvert = X % 3 == 0;
              break;
            case 3:
              bInvert = (X + Y) % 3 == 0;
              break;
            case 4:
              bInvert = (X / 3 + Y / 2) % 2 == 0;
              break;
            case 5:
              bInvert = X * Y % 2 + X * Y % 3 == 0;
              break;
            case 6:
              bInvert = (X * Y % 2 + X * Y % 3) % 2 == 0;
              break;
            case 7:
              bInvert = ((X + Y) % 2 + X * Y % 3) % 2 == 0;
              break;
            default:
              break;
          }
          if (bInvert && !IsFunction[GetIndex(X, Y)]) {
            Code.Modules[GetIndex(X, Y)] ^= 1;
          }
        }
      }
    }

    long GetPenaltyScore() const {
      long Result = 0;

      // Runs of one color, and patterns that look like finders
      for (const bool bColumns : {false, true}) {
        for (int Line = 0; Line < Size; Line++) {
          bool bRunColor = false;
          int RunLength = 0;
          FRunHistory History = {};
          for (int i = 0; i < Size; i++) {
            const bool bDark = bColumns ? IsDark(Line, i) : IsDark(i, Line);
            if (bDark == bRunColor) {
              RunLength++;
              if (RunLength == 5) {
                Result += PenaltyN1;
              } else if (RunLength > 5) {
                Result++;
              }
            } else {
              AddToHistory(RunLength, History);
              if (!bRunColor) {
                Result += CountFinderPatterns(History) * PenaltyN3;
              }
              bRunColor = bDark;
              RunLength = 1;
            }
          }
          // The light border ends the line
          if (bRunColor) {
            AddToHistory(RunLength, History);
            RunLength = 0;
          }
          AddToHistory(RunLength + Size, History);
          Result += CountFinderPatterns(History) * PenaltyN3;
        }
      }

      // Blocks of one color
      for (int Y = 0; Y < Size - 1; Y++) {
        for (int X = 0; X < Size - 1; X++) {
          const bool bDark = IsDark(X, Y);
          if (bDark == IsDark(X + 1, Y) && bDark == IsDark(X, Y + 1) &&
              bDark == IsDark(X + 1, Y + 1)) {
            Result += PenaltyN2;
          }
        }
      }

      // The balance of dark and light modules
      long NumDark = 0;
      for (const uint8_t Module : Code.Modules) {
        NumDark += Module;
      }
      const long Total = static_cast<long>(Size) * Size;
      const long K =
        (std::labs(NumDark * 20 - Total * 10) + Total - 1) / Total - 1;
      return Result + K * PenaltyN4;
    }

    static int CountFinderPatterns(const FRunHistory &History) {
      const int N = History[1];
      const bool bCore = N > 0 && History[2] == N && History[3] == N * 3 &&
        History[4] == N && History[5] == N;
      return (bCore && History[0] >= N * 4 && History[6] >= N ? 1 : 0) +
        (bCore && History[6] >= N * 4 && History[0] >= N ? 1 : 0);
    }

    void AddToHistory(int RunLength, FRunHistory &History) const {
      if (History[0] == 0) {
        // The light border before the first run
        RunLength += Size;
      }
      for (size_t i = History.size() - 1; i > 0; i--) {
        History[i] = History[i - 1];
      }
      History[0] = RunLength;
    }
  };

  static void AppendBits(uint32_t Value, int NumBits, FBytes &Bits) {
    for (int i = NumBits - 1; i >= 0; i--) {
      Bits.push_back(static_cast<uint8_t>((Value >> i) & 1));
    }
  }

  bool Encode(
    const uint8_t *Data,
    size_t Length,
    EErrorCorrection MinErrorCorrection,
    FQrCode &OutCode
  ) {
    // The most that version 40 holds, which also keeps the sums below small
    if (Length > 2953) {
      return false;
    }

    int Version = MinVersion;
    int NumCountBits = 0;
    size_t NumUsedBits = 0;
    for (;; Version++) {
      if (Version > MaxVersion) {
        return false;
      }
      NumCountBits = Version < 10 ? 8 : 16;
      NumUsedBits = 4 + static_cast<size_t>(NumCountBits) + Length * 8;
      const size_t Capacity =
        static_cast<size_t>(GetNumDataCodewords(Version, MinErrorCorrection)) *
        8;
      if (Length < (size_t(1) << NumCountBits) && NumUsedBits <= Capacity) {
        break;
      }
    }

    EErrorCorrection Ecc = MinErrorCorrection;
    for (const EErrorCorrection Level :
         {EErrorCorrection::Medium,
          EErrorCorrection::Quartile,
          EErrorCorrection::High}) {
      if (Level > Ecc &&
          NumUsedBits <=
            static_cast<size_t>(GetNumDataCodewords(Version, Level)) * 8) {
        Ecc = Level;
      }
    }

    // Mode, length, data, terminator, and padding
    const size_t NumCodewords =
      static_cast<size_t>(GetNumDataCodewords(Version, Ecc));
    const size_t CapacityBits = NumCodewords * 8;
    FBytes Bits;
    Bits.reserve(CapacityBits);
    AppendBits(4, 4, Bits);
    AppendBits(static_cast<uint32_t>(Length), NumCountBits, Bits);
    for (size_t i = 0; i < Length; i++) {
      AppendBits(Data[i], 8, Bits);
    }
    AppendBits(
      0, static_cast<int>(std::min<size_t>(4, CapacityBits - Bits.size())), Bits
    );
    AppendBits(0, static_cast<int>((8 - Bits.size() % 8) % 8), Bits);
    for (uint32_t Pad = 0xEC; Bits.size() < CapacityBits; Pad ^= 0xEC ^ 0x11) {
      AppendBits(Pad, 8, Bits);
    }

    FBytes Codewords(NumCodewords, 0);
    for (size_t i = 0; i < Bits.size(); i++) {
      Codewords[i >> 3] = static_cast<uint8_t>(
        Codewords[i >> 3] | (Bits[i] << (7 - static_cast<int>(i & 7)))
      );
    }

    OutCode.Version = Version;
    OutCode.Size = Version * 4 + 17;
    OutCode.ErrorCorrection = Ecc;
    FQrCodeBuilder(OutCode).Build(Codewords);
    return true;
  }

} // namespace RedwoodQrCode
