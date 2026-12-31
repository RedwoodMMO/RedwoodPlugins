// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include <cmath>

/**
 * The timing rules for loading a persisted GameplayEffect, kept free of any
 * engine state so they can be checked on their own. All times are in seconds.
 */
struct FRedwoodEffectTiming {
  struct FSaved {
    /** Until the effect expires when it was saved, negative if it never does */
    double TimeLeft = -1;

    /** Zero if the effect isn't periodic */
    double Period = 0;

    /**
     * Until the next period when the effect was saved. Negative if the period
     * was due but didn't execute yet, and zero if unknown (data from before this
     * was saved) or if the period was executing; both start a full period.
     */
    double PeriodTimeLeft = 0;
  };

  struct FRules {
    bool bKeepRemainingTime = false;
    bool bSkipOfflinePeriods = false;
    bool bCatchUpInfiniteEffects = false;

    /** Only limits effects that never expire. Zero or less is no limit. */
    int32 MaxInfiniteCatchUpPeriods = 0;
  };

  /** The times are floats because that is what the timers are set with */
  struct FLoaded {
    /** Zero if the effect expired, negative if it never does */
    float TimeLeft = -1;

    int32 PeriodsToExecute = 0;

    /** Periods that MaxInfiniteCatchUpPeriods removed from PeriodsToExecute */
    int32 PeriodsDropped = 0;

    /** From now until the next regular period */
    float NextPeriodDelay = 0;
  };

  static FLoaded Load(
    const FSaved &Saved, const FRules &Rules, double OfflineTime
  ) {
    const bool bInfinite = Saved.TimeLeft < 0;
    OfflineTime = FMath::Max(0.0, OfflineTime);

    // How long the effect was active while offline. An effect that never
    // expires is paused unless it catches up, so frequent short absences (e.g.
    // zone transfers) don't cost it any periods.
    double ActiveTime = 0;
    if (!Rules.bKeepRemainingTime) {
      if (!bInfinite) {
        ActiveTime = FMath::Min(OfflineTime, Saved.TimeLeft);
      } else if (Rules.bCatchUpInfiniteEffects && !Rules.bSkipOfflinePeriods) {
        ActiveTime = OfflineTime;
      }
    }

    FLoaded Loaded;
    Loaded.TimeLeft = bInfinite ? -1.f : float(Saved.TimeLeft - ActiveTime);

    const double Period = Saved.Period;
    if (Period <= 0) {
      return Loaded;
    }

    // Times pass through floats, so a period that is due at the very end of the
    // effect can seem to be slightly after it. The time left is rounded once when
    // saving and once when loading, by up to half a float step each.
    const double Rounding = bInfinite ? 0.0 : FloatStep(Saved.TimeLeft);
    const double Tolerance = FMath::Min(0.005 + Rounding, Period / 4);

    const double FirstPeriod =
      Saved.PeriodTimeLeft == 0 || Saved.PeriodTimeLeft > Period
      ? Period
      : Saved.PeriodTimeLeft;

    const double Elapsed =
      CountPeriods(Period, FirstPeriod, ActiveTime, Tolerance);

    // A period that was already due when saving isn't an offline period
    double ToExecute = Rules.bSkipOfflinePeriods
      ? CountPeriods(Period, FirstPeriod, 0, Tolerance)
      : Elapsed;

    if (bInfinite && Rules.MaxInfiniteCatchUpPeriods > 0) {
      const double Limited =
        FMath::Min(ToExecute, double(Rules.MaxInfiniteCatchUpPeriods));
      Loaded.PeriodsDropped = ToInt32(ToExecute - Limited);
      ToExecute = Limited;
    }
    Loaded.PeriodsToExecute = ToInt32(ToExecute);

    if (!bInfinite && Loaded.TimeLeft <= 0) {
      // The effect is about to be removed, or its stacking policy is about to
      // start it over
      Loaded.NextPeriodDelay = float(Period);
      return Loaded;
    }

    double NextPeriodDelay = FirstPeriod + Elapsed * Period - ActiveTime;

    if (!bInfinite) {
      // Move a period that is barely after the end to the end, because the
      // engine only executes it if it's due when the effect expires. This needs
      // the rounded end, which is when the effect really expires.
      const double End = Loaded.TimeLeft;
      const double PeriodsUntilEnd = FMath::Max(
        0.0, FMath::CeilToDouble((End - NextPeriodDelay) / Period)
      );
      const double AfterEnd = NextPeriodDelay + PeriodsUntilEnd * Period - End;

      if (AfterEnd > 0 && AfterEnd <= Tolerance) {
        NextPeriodDelay -= AfterEnd;
      }
    }

    // Rounding up could move the last period past the end again
    Loaded.NextPeriodDelay = RoundDown(NextPeriodDelay);

    return Loaded;
  }

private:
  static double CountPeriods(
    double Period, double FirstPeriod, double ActiveTime, double Tolerance
  ) {
    const double SinceFirstPeriod = ActiveTime + Tolerance - FirstPeriod;

    return SinceFirstPeriod < 0
      ? 0.0
      : 1.0 + FMath::FloorToDouble(SinceFirstPeriod / Period);
  }

  /** The distance to the next float */
  static double FloatStep(double Value) {
    const float Rounded = float(Value);
    return double(std::nextafter(Rounded, MAX_flt)) - Rounded;
  }

  /** The largest float that isn't above the (positive) value */
  static float RoundDown(double Value) {
    const float Rounded = float(Value);
    return Rounded > Value ? std::nextafter(Rounded, 0.f) : Rounded;
  }

  static int32 ToInt32(double Value) {
    return int32(FMath::Min(Value, double(MAX_int32)));
  }
};
