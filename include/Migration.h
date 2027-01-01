#pragma once
#include <filesystem>
#include <string>
#include <vector>

// Moving existing (unencrypted) data into a login, release 2.1.
namespace Migration {

// The unprotected data files the app itself wrote in `dir` (not other files, not subfolders):
// expenses.json and its .bak/.tmp, expenses.*.json copies (version, before-reset,
// before-restore, corrupt), and category_rules.json with its .bak/.tmp.
std::vector<std::filesystem::path> PlainDataFiles(const std::filesystem::path& dir);

// Overwrites a file with zeros, then deletes it. On SSDs the old bytes may survive in spare
// flash blocks, so this is "best effort", but it stops the file being undeleted or read by
// normal tools. Returns false if the file could not be deleted.
bool ShredFile(const std::filesystem::path& file);

// Shreds every PlainDataFiles(dir) entry. Returns the files that could not be removed.
std::vector<std::filesystem::path> RemovePlainData(const std::filesystem::path& dir);

} // namespace Migration
