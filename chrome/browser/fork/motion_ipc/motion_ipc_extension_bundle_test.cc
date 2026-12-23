// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.
// Standalone filesystem-only checks. Leaves its disposable fixtures in the
// isolated output; never opens a profile or starts an extension/browser.
#include <sys/stat.h>
#include <unistd.h>
#include "base/check.h"
#include "base/files/file_util.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "chrome/browser/fork/motion_ipc/motion_ipc_extension_bundle.h"

namespace motion_ipc {
namespace {
base::FilePath Fixture(const base::FilePath& parent, const char* name,
                       const base::FilePath& source, bool background = true) {
  auto root = parent.AppendASCII(name).AppendASCII("scripts/browser-service/vendor/extension");
  CHECK(base::CreateDirectory(root.AppendASCII("tools")));
  CHECK(base::CreateDirectory(root.AppendASCII("src/core")));
  for (const char* file : {"manifest.json", "popup-native.js", "tools/probe.html",
                          "src/native-bootstrap.js", "src/core/native-muse-proxy.js"})
    CHECK(base::CopyFile(source.AppendASCII(file), root.AppendASCII(file)));
  if (background) CHECK(base::CopyFile(source.AppendASCII("src/background.js"),
                                      root.AppendASCII("src/background.js")));
  return base::MakeAbsoluteFilePath(root);
}
void Manifest(const base::FilePath& path, const base::DictValue& manifest) {
  auto json = base::WriteJson(manifest);
  CHECK(json);
  CHECK(base::WriteFile(path.AppendASCII("manifest.json"), *json));
}
}
void CheckExtensionBundle(const base::FilePath& fixture, const base::FilePath& source) {
  std::string json;
  CHECK(base::ReadFileToString(fixture, &json));
  auto shared = base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  CHECK(shared && shared->is_dict());
  const auto* declaration = shared->GetDict().FindDict("extensionBundle");
  const auto* command = shared->GetDict().FindDict("provision");
  const auto* result = shared->GetDict().FindDict("provisionResult");
  CHECK(declaration && command && result);
  CHECK_EQ(command->size(), 1u);
  CHECK(command->FindString("profileDirectory"));
  CHECK(result->FindBool("developerMode").value_or(false));
  CHECK_EQ(*declaration->FindString("id"), *result->FindString("extensionId"));
  CHECK_EQ(*declaration->FindString("version"), *result->FindString("version"));
  CHECK(ParseExtensionBundle(*declaration));
  auto invalid = declaration->Clone();
  invalid.Set("id", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
  CHECK(!ParseExtensionBundle(invalid));
  invalid = declaration->Clone();
  invalid.Set("path", "relative/scripts/browser-service/vendor/extension");
  CHECK(!ParseExtensionBundle(invalid));
  invalid.Set("path", "/outside/arbitrary-extension");
  CHECK(!ParseExtensionBundle(invalid));
  invalid.Set("path", "/outside/../scripts/browser-service/vendor/extension");
  CHECK(!ParseExtensionBundle(invalid));
  invalid = declaration->Clone();
  invalid.Set("version", "not-a-version");
  CHECK(!ParseExtensionBundle(invalid));

  auto binding = declaration->Clone();
  binding.Set("path", source.value());
  // The wire fixture's version is synthetic; validate the live source against
  // its own manifest version so extension bumps do not invalidate this test.
  CHECK(base::ReadFileToString(source.AppendASCII("manifest.json"), &json));
  auto source_manifest = base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  CHECK(source_manifest && source_manifest->is_dict());
  const auto* source_version = source_manifest->GetDict().FindString("version");
  CHECK(source_version);
  binding.Set("version", *source_version);
  auto bundle = ParseExtensionBundle(binding);
  CHECK(bundle);
  CHECK(ValidateExtensionBundle(*bundle).empty());  // Read-only canonical source.
  base::FilePath directory;
  CHECK(base::CreateTemporaryDirInDir(base::MakeAbsoluteFilePath(base::FilePath(".")),
                                      "motion-ipc-bundle-test-", &directory));
  auto good = Fixture(directory, "good", source);
  bundle->path = good;
  CHECK(ValidateExtensionBundle(*bundle).empty());
  CHECK(base::ReadFileToString(good.AppendASCII("manifest.json"), &json));
  auto original = base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  CHECK(original && original->is_dict());
  auto changed = original->GetDict().Clone();
  changed.Set("key", "YmFkLWtleQ==");
  CHECK(!NativeExtensionManifest(changed, bundle->version));
  auto wrong_key = Fixture(directory, "key", source);
  Manifest(wrong_key, changed);
  bundle->path = wrong_key;
  CHECK(!ValidateExtensionBundle(*bundle).empty());
  changed = original->GetDict().Clone();
  changed.SetByDottedPath("background.service_worker", "other.js");
  CHECK(!NativeExtensionManifest(changed, bundle->version));
  changed = original->GetDict().Clone();
  changed.Set("permissions", base::ListValue().Append("nativeMessaging"));
  CHECK(!NativeExtensionManifest(changed, bundle->version));
  changed = original->GetDict().Clone();
  CHECK(changed.FindList("permissions")->EraseValue(base::Value("alarms")));
  CHECK(!NativeExtensionManifest(changed, bundle->version));
  changed = original->GetDict().Clone();
  changed.FindList("permissions")->Append("history");
  CHECK(!NativeExtensionManifest(changed, bundle->version));
  changed = original->GetDict().Clone();
  changed.Set("manifest_version", 2);
  CHECK(!NativeExtensionManifest(changed, bundle->version));
  CHECK(!NativeExtensionManifest(original->GetDict(), "999.0"));

  bundle->path = Fixture(directory, "missing", source, false);
  CHECK(!ValidateExtensionBundle(*bundle).empty());
  auto symlink = Fixture(directory, "symlink", source);
  CHECK(base::CreateSymbolicLink(good.AppendASCII("popup-native.js"), symlink.AppendASCII("redirect.js")));
  bundle->path = symlink;
  CHECK(!ValidateExtensionBundle(*bundle).empty());
  auto hardlink = Fixture(directory, "hardlink", source);
  CHECK_EQ(link(hardlink.AppendASCII("popup-native.js").value().c_str(),
                hardlink.AppendASCII("duplicate.js").value().c_str()), 0);
  bundle->path = hardlink;
  CHECK(!ValidateExtensionBundle(*bundle).empty());
  auto fifo = Fixture(directory, "fifo", source);
  CHECK_EQ(mkfifo(fifo.AppendASCII("not-a-module.js").value().c_str(), 0600), 0);
  bundle->path = fifo;
  CHECK(!ValidateExtensionBundle(*bundle).empty());
  auto alias = directory.AppendASCII("alias");
  CHECK(base::CreateSymbolicLink(directory.AppendASCII("good"), alias));
  bundle->path = alias.AppendASCII("scripts/browser-service/vendor/extension");
  CHECK(!ValidateExtensionBundle(*bundle).empty());
}
}  // namespace motion_ipc
