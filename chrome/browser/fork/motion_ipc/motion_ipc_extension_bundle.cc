// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.
#include "chrome/browser/fork/motion_ipc/motion_ipc_extension_bundle.h"
#include <sys/stat.h>
#include <set>
#include "base/base64.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_util.h"
#include "base/json/json_reader.h"
#include "base/version.h"
#include "chrome/browser/fork/motion_ipc/motion_ipc_bootstrap.h"
#include "components/crx_file/id_util.h"

namespace motion_ipc {
namespace {
bool StringsEqual(const base::ListValue* list, std::set<std::string> expected) {
  if (!list || list->size() != expected.size()) return false;
  for (const auto& item : *list)
    if (!item.is_string() || !expected.erase(item.GetString())) return false;
  return expected.empty();
}
bool RegularTree(const base::FilePath& root) {
  // Check every ancestor, not just realpath(root): a symlink redirect is not a
  // trusted source boundary. UnpackedInstaller itself permits symlinks, so the
  // app-specific validation must refuse them before handing it this bundle.
  for (auto path = root; path != path.DirName(); path = path.DirName()) {
    struct stat info;
    if (lstat(path.value().c_str(), &info) || !S_ISDIR(info.st_mode)) return false;
  }
  base::FileEnumerator files(root, true, base::FileEnumerator::FILES |
      base::FileEnumerator::DIRECTORIES | base::FileEnumerator::SHOW_SYM_LINKS,
      {}, base::FileEnumerator::FolderSearchPolicy::ALL,
      base::FileEnumerator::ErrorPolicy::STOP_ENUMERATION);
  size_t count = 0;
  int64_t bytes = 0;
  for (auto path = files.Next(); !path.empty(); path = files.Next()) {
    const auto info = files.GetInfo();
    if (++count > 4096 || (!S_ISREG(info.stat().st_mode) && !S_ISDIR(info.stat().st_mode)))
      return false;
    if (!info.IsDirectory()) {
      if (info.stat().st_nlink != 1 || info.GetSize() < 0 ||
          info.GetSize() > 8 * 1024 * 1024) return false;
      bytes += info.GetSize();
      if (bytes > 64 * 1024 * 1024) return false;
    }
  }
  return files.GetError() == base::File::FILE_OK;
}
bool Contains(const base::FilePath& root, const char* relative,
              std::initializer_list<std::string_view> required) {
  std::string source;
  if (!base::ReadFileToStringWithMaxSize(root.AppendASCII(relative), &source,
                                        1024 * 1024)) return false;
  for (auto text : required) if (!source.contains(text)) return false;
  return true;
}
}
std::optional<ExtensionBundle> ParseExtensionBundle(const base::DictValue& binding) {
  const auto* path = binding.FindString("path");
  const auto* version = binding.FindString("version");
  const auto* id = binding.FindString("id");
  if (binding.size() != 3 || !path || !version || !id || *id != kBootstrapExtension ||
      path->size() > 4096 || path->find('\0') != std::string::npos ||
      version->size() > 32 || !base::Version(*version).IsValid()) return std::nullopt;
  base::FilePath root(*path);
  if (!root.IsAbsolute() || root.ReferencesParent() || root.StripTrailingSeparators() != root ||
      !path->ends_with("/scripts/browser-service/vendor/extension")) return std::nullopt;
  return ExtensionBundle{root, *version};
}
bool NativeExtensionManifest(const base::DictValue& manifest, const std::string& version) {
  const auto* key = manifest.FindString("key");
  const auto* installed_version = manifest.FindString("version");
  const auto* worker = manifest.FindStringByDottedPath("background.service_worker");
  const auto* type = manifest.FindStringByDottedPath("background.type");
  std::string public_key;
  if (!key || !base::Base64Decode(*key, &public_key) ||
      crx_file::id_util::GenerateId(public_key) != kBootstrapExtension ||
      !installed_version || *installed_version != version ||
      manifest.FindInt("manifest_version") != 3 || !worker || *worker != "popup-native.js" ||
      !type || *type != "module" || manifest.FindString("incognito") == nullptr ||
      *manifest.FindString("incognito") != "not_allowed" ||
      manifest.contains("optional_permissions") || manifest.contains("optional_host_permissions"))
    return false;
  return StringsEqual(manifest.FindList("permissions"), {"tabs", "scripting", "nativeMessaging", "alarms",
      "debugger", "storage", "proxy", "webRequest", "webRequestAuthProvider"}) &&
      StringsEqual(manifest.FindList("host_permissions"), {"http://*/*", "https://*/*"});
}
std::string ValidateExtensionBundle(const ExtensionBundle& bundle) {
  if (base::MakeAbsoluteFilePath(bundle.path) != bundle.path || !RegularTree(bundle.path))
    return "Bundled extension path must be a canonical regular directory without symlinks";
  std::string json;
  if (!base::ReadFileToStringWithMaxSize(bundle.path.AppendASCII("manifest.json"), &json, 65536))
    return "Bundled extension manifest unavailable";
  auto value = base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  if (!value || !value->is_dict() || !NativeExtensionManifest(value->GetDict(), bundle.version))
    return "Bundled extension ID, version, permissions or worker contract mismatch";
  if (!Contains(bundle.path, "tools/probe.html", {"type=\"module\"", "../src/native-bootstrap.js"}) ||
      !Contains(bundle.path, "src/native-bootstrap.js", {"com.motionscript.bootstrap", "connectNative"}) ||
      !Contains(bundle.path, "popup-native.js", {"NativeMuseProxy", "./src/core/native-muse-proxy.js"}) ||
      !Contains(bundle.path, "src/background.js", {"startNativeAnchor", "startNativeLogin"}) ||
      !Contains(bundle.path, "src/core/native-muse-proxy.js", {"NativeMuseProxy"}))
    return "Bundled extension bootstrap or native worker files missing or incompatible";
  return {};
}
}  // namespace motion_ipc
