"""Inject the build timestamp as -DSNAPIX_BUILD_EPOCH.

The clock uses this as a floor: the device cannot legitimately believe it is
earlier than the firmware running on it. That single constant is what lets a
manually-set clock reject epoch-zero and garbage without knowing the real
time (see src/core/ClockModel.h).

Uses SOURCE_DATE_EPOCH when set so reproducible builds stay reproducible.
"""
import os
import time

Import("env")  # noqa: F821  (injected by PlatformIO)

epoch = int(os.environ.get("SOURCE_DATE_EPOCH", time.time()))
env.Append(CPPDEFINES=[("SNAPIX_BUILD_EPOCH", str(epoch))])  # noqa: F821
print(f"build epoch: {epoch}")
