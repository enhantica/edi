// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <filesystem>
#include <memory>

/// The file at `path`, locked exclusively as another running app does while it clears the data cache; let go with the
/// handle. Null when it cannot be locked.
std::shared_ptr<const void> held_lock(const std::filesystem::path& path);
