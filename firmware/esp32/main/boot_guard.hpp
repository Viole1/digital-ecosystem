#pragma once

// A general safety net against *any* future crash loop, regardless of its root cause.
//
// This project has already found and fixed one crash-loop bug (a compiler inlining quirk that
// broke a try/catch landing pad -- see docs/esp32-autonomy.md, section 15). That specific bug is
// fixed, but there is no way to prove no other one exists: embedded C++ toolchains, flash wear,
// marginal power supplies and cosmic-ray bit flips can all eventually produce a crash nobody
// anticipated. If that ever happens again, the single worst thing the device can do is restart as
// fast as possible, forever:
//
//   - Every restart re-initialises WiFi and re-reads the snapshot partition -- real CPU and radio
//     work, repeated with no idle time in between. Sustained back-to-back restarts can measurably
//     heat the chip (this is suspected to be the cause of an 80 degC reading observed during this
//     project's own crash-loop debugging session, well above the ~47-50 degC seen in normal 24/7
//     operation).
//   - It wears the flash partition that stores snapshots, since a fresh boot may trigger a fresh
//     read of it every time.
//   - A tight loop is awkward to notice and debug: by the time someone looks at the serial log,
//     thousands of near-identical lines have scrolled past.
//
// boot_guard_on_start() must be called once, at the very start of app_main(), before anything else
// (WiFi, the simulation task, snapshot loading). It counts consecutive boots that never reached
// "stable" (see boot_guard_arm_stability_timer()) using RTC "no-init" memory, which survives a
// software reset/panic/watchdog reboot but is reset to indeterminate contents on a genuine
// power-on -- exactly the distinction needed to tell a real crash loop apart from someone simply
// power-cycling the board a few times. Once a handful of quick reboots have been seen in a row, it
// blocks for a growing delay before returning, so even an unknown future bug cannot reboot hotter
// and faster than this ceiling allows.
void boot_guard_on_start();

// Call once, right after boot_guard_on_start(), during startup. Schedules a one-shot timer that
// resets the crash-loop counter once the device has stayed up for `stable_after_ms` -- so a single
// crash (or a deliberate manual reset) never permanently slows down every later boot.
void boot_guard_arm_stability_timer(unsigned stable_after_ms);
