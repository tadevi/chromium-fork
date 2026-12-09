// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PROFILES_NUKE_PROFILE_DIRECTORY_UTILS_H_
#define CHROME_BROWSER_PROFILES_NUKE_PROFILE_DIRECTORY_UTILS_H_

#include "base/functional/callback_forward.h"

namespace base {
class FilePath;
class Value;
}

class PrefService;

// Flushes `local_state` immediately on platforms where cached processes may be
// terminated without running browser shutdown steps (e.g. Android).
void FlushLocalStateIfNeeded(PrefService* local_state);

// Physically remove deleted profile directories from disk.
void NukeDeletedProfilesFromDisk();

// Directory-only deletion skips external caches and OS integration.
enum class ProfileDeletionScope { kFull, kDirectoryOnly };

// Key for directory-only entries in prefs::kProfilesDeleted. Full deletions
// continue to use plain file path values.
inline constexpr char kDirectoryOnlyProfileDeletion[] = "directory_only";
base::Value MakeProfileDeletionEntry(const base::FilePath& path,
                                     ProfileDeletionScope scope);

// Physically removes a deleted directory from disk. Afterwards, calls
// |done_callback| on the UI thread.
void NukeProfileFromDisk(const base::FilePath& profile_path,
                         ProfileDeletionScope scope,
                         base::OnceClosure done_callback);

// These queries must run on the UI sequence.
ProfileDeletionScope GetProfileDeletionScope(const base::FilePath& path);
bool IsProfileDirectoryPendingDeletion(const base::FilePath& path);

// Returns if profile is marked for deletion.
bool IsProfileDirectoryMarkedForDeletion(const base::FilePath& profile_path);

// Cancel a scheduling deletion, so ScheduleProfileDirectoryForDeletion can be
// called again successfully.
void CancelProfileDeletion(const base::FilePath& path);

// Schedule a profile for deletion if it isn't already scheduled.
// Returns whether the profile has been newly scheduled.
bool ScheduleProfileDirectoryForDeletion(
    const base::FilePath& path,
    ProfileDeletionScope scope = ProfileDeletionScope::kFull);

// Marks the profile path for deletion. It will be deleted when
// `NukeDeletedProfilesFromDisk()` is called.
void MarkProfileDirectoryForDeletion(const base::FilePath& path);

#endif  // CHROME_BROWSER_PROFILES_NUKE_PROFILE_DIRECTORY_UTILS_H_
