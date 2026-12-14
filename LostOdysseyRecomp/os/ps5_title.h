#pragma once

#include <os/platform.h>

#if LO_PLATFORM_PS5
#include <filesystem>
#include <string>

// PlayStation 5 homebrew title setup (docs/PS5.md).
namespace os::ps5
{
// The title's own folder while it runs: /data/homebrew/<TITLE_ID>/ mounted at
// /app0, and what the console's FTP server shows. The installed files (game,
// shaders, cache) are read from here.
std::filesystem::path TitleDirectory();

// Where the title writes: /app0 when it can, else FallbackDirectory. An
// install on an external drive (/mnt/ext1/...) ran with a /app0 nothing could
// be written to: no boot.txt, logs, settings or saves. Decided once, at the
// first call (the first boot.txt line), by statfs (read-only mount) and a test
// write; /app0/LO_TEST_READONLY containing 1 forces the fallback for testing.
const char* WritableDirectory();
inline constexpr const char* FallbackDirectory = "/data/LostOdysseyRecomp";
bool UsingFallbackDirectory();
// How /app0 is mounted (filesystem, source, flags), for boot.txt and the log.
const char* TitleMountDescription();
// When the fallback is in use: copies the title folder's save, profile and
// settings.ini into it the first time (a read-only folder can still hold saves
// copied in by FTP), and shows a notification saying where files now go.
void PrepareFallbackDirectory();

// Run first in main: standard error to klog (and the console's debug output),
// the IEEE floating-point state other x86-64 systems start in (a title starts
// with flush-to-zero and denormals-are-zero, and the platform's pthread_create
// copies the creator's state to each thread), the working directory set to
// the title folder (a title has none worth trusting), and Vulkan resolved
// through the RADV linked into the title (volk, which plume uses).
void InitializeTitle();

// One line to /app0/boot.txt (opened afresh by the first line of a run,
// written through and closed each time, so it survives a crash) and to klog.
// Safe before main and before the runtime's log exists.
void Breadcrumb(const char* line);
// A notification on the PS5's screen (the shell's toast), for errors a player
// must see before the title closes.
void Notify(const char* text);

// LO_PS5_VIDEO_PROBE=1: what the display output accepts for HDR, logged to
// boot.txt, with test patterns on screen (os/ps5_video_probe.cpp). The title
// quits afterwards.
void RunVideoOutProbe();

// The peak luminance (nits) set in the console's Settings > Screen and Video >
// Adjust HDR, which titles are meant to tone map to; 0 when unavailable. The
// first call logs the raw answer.
float SystemHdrPeakNits();

// Guest thread placement (LO_PS5_PIN, default 1). The game keeps several
// worker threads spinning; on the console's SMT cores a spinner on the main
// thread's sibling slows it. 0: no placement. 1: every guest thread except
// the main one is kept off the main core (the first core of the title and its
// SMT sibling, found by timing). 2: as 1, and the main thread is held on that
// core. Call PlaceGuestMainThread on the guest main thread before it runs and
// PlaceGuestWorkerThread on each other guest thread.
void PlaceGuestMainThread();

// One log line with the title heap (segments, mapped, peak, libc fallbacks)
// and the direct memory still free; StartMemoryLog repeats it every 30 s.
void LogMemory(const char* why);
void StartMemoryLog();
// os/ps5_alloc_trace.cpp: C++ blocks of 256 KiB or more, by caller.
std::string LargeAllocationSummary();
bool LargeAllocationsGrew(size_t step);
void PlaceGuestWorkerThread(uint32_t function, uint32_t flags);
}
#endif
