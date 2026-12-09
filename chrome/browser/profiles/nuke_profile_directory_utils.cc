// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/profiles/nuke_profile_directory_utils.h"

#include <map>

#include "base/check_op.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/json/values_util.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_metrics.h"
#include "chrome/common/chrome_paths_internal.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/base_paths.h"
#include "base/path_service.h"
#endif

namespace {

bool ShouldDeleteCacheDirectory(const base::FilePath& cache_path) {
#if BUILDFLAG(IS_ANDROID)
  // On Android, `GetUserCacheDirectory()` places secondary profiles' caches
  // under `base::DIR_CACHE` when `kAndroidKeepProfilePartitionDirsInCacheDir`
  // is enabled and the profile lives under `DIR_USER_DATA`. Otherwise (e.g.,
  // killswitch disabled, tests with profiles outside `DIR_USER_DATA`, or the
  // initial profile), it returns the shared `base::DIR_CACHE` root itself,
  // which must never be deleted.
  base::FilePath cache_root;
  return base::PathService::Get(base::DIR_CACHE, &cache_root) &&
         cache_root.IsParent(cache_path);
#else
  return true;
#endif
}

// Used in metrics for NukeProfileFromDisk(). Keep in sync with enums.xml.
//
// Entries should not be renumbered and numeric values should never be reused.
//
// Note: there are maximum 3 attempts to nuke a profile.
enum class NukeProfileResult {
  // Success values. Make sure they are consecutive.
  kSuccessFirstAttempt = 0,
  kSuccessSecondAttempt = 1,
  kSuccessThirdAttempt = 2,

  // Failure values. Make sure they are consecutive.
  kFailureFirstAttempt = 10,
  kFailureSecondAttempt = 11,
  kFailureThirdAttempt = 12,
  kMaxValue = kFailureThirdAttempt,
};

const size_t kNukeProfileMaxRetryCount = 3;

// Profile deletion can pass through two stages:
enum class ProfileDeletionStage {
  // At SCHEDULING stage some actions are made before profile deletion,
  // where one of them is the closure of browser windows. Deletion is cancelled
  // if the user choose explicitly not to close any of the tabs.
  SCHEDULING,
  // At MARKED stage profile can be safely removed from disk.
  MARKED
};

struct ProfileDeletion {
  ProfileDeletionStage stage;
  ProfileDeletionScope scope;
};
using ProfileDeletionMap = std::map<base::FilePath, ProfileDeletion>;
ProfileDeletionMap& ProfilesToDelete() {
  static base::NoDestructor<ProfileDeletionMap> profiles_to_delete;
  return *profiles_to_delete;
}

NukeProfileResult GetNukeProfileResult(size_t retry_count, bool success) {
  CHECK_LT(retry_count, kNukeProfileMaxRetryCount, base::NotFatalUntil::M162);
  const size_t value =
      retry_count +
      static_cast<size_t>(success ? NukeProfileResult::kSuccessFirstAttempt
                                  : NukeProfileResult::kFailureFirstAttempt);
  CHECK_LE(value, static_cast<size_t>(NukeProfileResult::kMaxValue),
           base::NotFatalUntil::M162);
  return static_cast<NukeProfileResult>(value);
}

// Implementation of NukeProfileFromDisk(), retrying at most |max_retry_count|
// times on failure. |retry_count| (initially 0) keeps track of the
// number of attempts so far.
void NukeProfileFromDiskImpl(const base::FilePath& profile_path,
                             ProfileDeletionScope scope,
                             size_t retry_count,
                             size_t max_retry_count,
                             base::OnceClosure done_callback) {
  // TODO(crbug.com/40756611): Make FileSystemProxy/FileSystemImpl expose its
  // LockTable, and/or fire events when locks are released. That way we could
  // wait for all the locks in |profile_path| to be released, rather than having
  // this retry logic.
  const base::TimeDelta kRetryDelay = base::Seconds(1);

  base::FilePath cache_path;
  if (scope == ProfileDeletionScope::kFull) {
    chrome::GetUserCacheDirectory(profile_path, &cache_path);
  }
  bool success = base::DeletePathRecursively(profile_path);
  if (scope == ProfileDeletionScope::kFull &&
      ShouldDeleteCacheDirectory(cache_path)) {
    success = base::DeletePathRecursively(cache_path) && success;
  }

  base::UmaHistogramEnumeration("Profile.NukeFromDisk.Result",
                                GetNukeProfileResult(retry_count, success));

  if (!success && retry_count < max_retry_count - 1) {
    // Failed, try again in |kRetryDelay| seconds.
    base::ThreadPool::PostDelayedTask(
        FROM_HERE,
        {base::MayBlock(), base::TaskPriority::BEST_EFFORT,
         base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN},
        base::BindOnce(&NukeProfileFromDiskImpl, profile_path, scope,
                       retry_count + 1, max_retry_count,
                       std::move(done_callback)),
        kRetryDelay);
    return;
  }

  // Keep the directory-only journal entry if deletion failed, so it can be
  // retried at the next startup without falling back to full cleanup.
  if (done_callback && (success || scope == ProfileDeletionScope::kFull)) {
    content::GetUIThreadTaskRunner({})->PostTask(FROM_HERE,
                                                std::move(done_callback));
  }
}

}  // namespace

void FlushLocalStateIfNeeded(PrefService* local_state) {
#if BUILDFLAG(IS_ANDROID)
  // Android terminates cached processes via SIGKILL without running browser
  // shutdown hooks, so flush Local State immediately.
  if (local_state) {
    local_state->CommitPendingWrite();
  }
#endif
}

void NukeDeletedProfilesFromDisk() {
  for (const auto& [path, deletion] : ProfilesToDelete()) {
    if (deletion.stage == ProfileDeletionStage::MARKED) {
      NukeProfileFromDiskImpl(path, deletion.scope, /*retry_count=*/0,
                              /*max_retry_count=*/1, base::OnceClosure());
    }
  }
  ProfilesToDelete().clear();
}

void NukeProfileFromDisk(const base::FilePath& profile_path,
                         ProfileDeletionScope scope,
                         base::OnceClosure done_callback) {
  NukeProfileFromDiskImpl(profile_path, scope, /*retry_count=*/0,
                          kNukeProfileMaxRetryCount, std::move(done_callback));
}

base::Value MakeProfileDeletionEntry(const base::FilePath& path,
                                     ProfileDeletionScope scope) {
  auto basename = base::FilePathToValue(path.BaseName());
  if (scope == ProfileDeletionScope::kFull) {
    return basename;
  }
  base::DictValue entry;
  entry.Set(kDirectoryOnlyProfileDeletion, std::move(basename));
  return base::Value(std::move(entry));
}

ProfileDeletionScope GetProfileDeletionScope(const base::FilePath& path) {
  const auto it = ProfilesToDelete().find(path);
  if (it != ProfilesToDelete().end()) {
    return it->second.scope;
  }
  // Startup cleanup may run in a different process from the deletion request.
  // The persisted scope must also govern observers of profile removal then.
  if (auto* state =
          g_browser_process ? g_browser_process->local_state() : nullptr;
      state && state->FindPreference(prefs::kProfilesDeleted) &&
      state->GetList(prefs::kProfilesDeleted)
          .contains(MakeProfileDeletionEntry(
                        path, ProfileDeletionScope::kDirectoryOnly)
                        .GetDict())) {
    return ProfileDeletionScope::kDirectoryOnly;
  }
  return ProfileDeletionScope::kFull;
}

bool IsProfileDirectoryPendingDeletion(const base::FilePath& path) {
  return ProfilesToDelete().contains(path);
}

bool IsProfileDirectoryMarkedForDeletion(const base::FilePath& profile_path) {
  const auto it = ProfilesToDelete().find(profile_path);
  return it != ProfilesToDelete().end() &&
         it->second.stage == ProfileDeletionStage::MARKED;
}

void CancelProfileDeletion(const base::FilePath& path) {
  CHECK(
      !ProfilesToDelete().contains(path) ||
          ProfilesToDelete().at(path).stage == ProfileDeletionStage::SCHEDULING,
      base::NotFatalUntil::M162);
  ProfilesToDelete().erase(path);
  ProfileMetrics::LogProfileDeleteUser(ProfileMetrics::DELETE_PROFILE_ABORTED);
}

bool ScheduleProfileDirectoryForDeletion(const base::FilePath& path,
                                         ProfileDeletionScope scope) {
  return ProfilesToDelete()
      .try_emplace(path,
                   ProfileDeletion{ProfileDeletionStage::SCHEDULING, scope})
      .second;
}

void MarkProfileDirectoryForDeletion(const base::FilePath& path) {
  auto it =
      ProfilesToDelete()
          .try_emplace(path, ProfileDeletion{ProfileDeletionStage::SCHEDULING,
                                             ProfileDeletionScope::kFull})
          .first;
  CHECK_EQ(it->second.stage, ProfileDeletionStage::SCHEDULING,
           base::NotFatalUntil::M162);
  it->second.stage = ProfileDeletionStage::MARKED;
  // Remember that this profile was deleted and files should have been deleted
  // on shutdown. In case of a crash remaining files are removed on next start.
  PrefService* local_state = g_browser_process->local_state();
  {
    ScopedListPrefUpdate deleted_profiles(local_state, prefs::kProfilesDeleted);
    deleted_profiles->Append(MakeProfileDeletionEntry(path, it->second.scope));
  }

  // Set profile as ephemeral.
  ProfileAttributesEntry* entry = g_browser_process->profile_manager()
                                      ->GetProfileAttributesStorage()
                                      .GetProfileAttributesWithPath(path);
  if (entry && !entry->IsEphemeral()) {
    entry->SetIsEphemeral(true);
    entry->SetIsOmitted(true);
  }
  FlushLocalStateIfNeeded(local_state);
}
